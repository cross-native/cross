// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/known_extension.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

// A comparison writes 0 or 1 to its whole register, so widening it or
// masking it with an odd constant is a no-op when that is its only use:
// the comparison defines the result instead.
bool MachineLowerer::fold_boolean_extensions(machine::Function& function) {
    if (!options_.machine_combine) return false;
    const auto count = function.virtual_registers.size();
    std::vector<unsigned> uses(count);
    std::vector<machine::Instruction*> definitions(count);
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            for (const auto use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < count) {
                    ++uses[use.id];
                }
            }
            for (const auto& operand : instruction.operands) {
                const auto* reg =
                    std::get_if<machine::RegisterOperand>(&operand);
                if (reg && instruction.opcode == Opcode::Phi &&
                    reg->value.kind == machine::RegisterKind::Virtual &&
                    reg->value.id < count) {
                    ++uses[reg->value.id];
                }
            }
            for (const auto definition : instruction.defs) {
                if (definition.kind == machine::RegisterKind::Virtual &&
                    definition.id < count) {
                    definitions[definition.id] = &instruction;
                }
            }
        }
    }
    // A widening that a return absorbed stays behind until dead-code
    // elimination; it does not count as a use, and leaves with the
    // value it reads.
    std::vector<bool> folded(count);
    std::unordered_set<const machine::Instruction*> unread;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            const bool dead =
                instruction.kind == machine::InstructionKind::Target &&
                !instruction.may_load && !instruction.may_store &&
                !instruction.has_side_effects && !instruction.patch &&
                !instruction.defs.empty() &&
                std::all_of(instruction.defs.begin(),
                            instruction.defs.end(),
                            [&](machine::Register definition) {
                                return definition.kind ==
                                           machine::RegisterKind::Virtual &&
                                    definition.id < count &&
                                    uses[definition.id] == 0;
                            });
            if (!dead) continue;
            unread.insert(&instruction);
            for (const auto use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < count && uses[use.id] != 0) {
                    --uses[use.id];
                }
            }
        }
    }
    const auto boolean = [](Opcode opcode) {
        return opcode == Opcode::Iszero || opcode == Opcode::Fiszero ||
            (opcode >= Opcode::CmpEq && opcode <= Opcode::CmpUge) ||
            (opcode >= Opcode::FcmpEq && opcode <= Opcode::FcmpGe);
    };
    // Decide every fold before any block is compacted, so definitions
    // stay valid and a folded widening can feed the next one.
    bool changed = false;
    std::optional<bool> register_result;
    std::vector<std::vector<bool>> removed;
    for (auto& block : function.blocks) {
        removed.emplace_back(block.instructions.size());
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            auto& value = block.instructions[index];
            const auto opcode = decode_opcode(value.opcode);
            const auto* mask = opcode == Opcode::And &&
                    value.operands.size() == 2
                ? std::get_if<machine::ImmediateOperand>(
                      &value.operands[1])
                : nullptr;
            const bool widening = opcode == Opcode::Zext ||
                opcode == Opcode::Sext || (mask && (mask->value & 1U) != 0);
            const bool returns =
                value.kind == machine::InstructionKind::Return &&
                value.result_extension != machine::ExtensionKind::None;
            if ((!widening && !returns) ||
                (widening &&
                 value.kind != machine::InstructionKind::Target) ||
                value.uses.size() != 1) {
                continue;
            }
            const auto source = value.uses.front();
            if (source.kind != machine::RegisterKind::Virtual ||
                source.id >= count || uses[source.id] != 1 ||
                !definitions[source.id] ||
                ((opcode == Opcode::Sext ||
                  (returns && value.result_extension ==
                                  machine::ExtensionKind::Sign)) &&
                 source.mode.bits < 2)) {
                continue;
            }
            auto& comparison = *definitions[source.id];
            if (comparison.kind != machine::InstructionKind::Target ||
                comparison.defs.size() != 1 ||
                !boolean(decode_opcode(comparison.opcode))) {
                continue;
            }
            if (returns) {
                // A return that absorbed the widening places the value
                // as is when one register carries the whole result.
                if (!register_result) {
                    const auto& entity = hir_.function(function.source);
                    const auto* abi = managed_abi_model(
                        hir_, entity, subtarget_, options_);
                    const auto layout = abi
                        ? classify_function_interface(entity, *abi)
                        : std::optional<ManagedSignatureLayout>{};
                    register_result = layout &&
                        layout->results.size() == 1 &&
                        !layout->results.front().indirect &&
                        layout->results.front().pieces.size() == 1 &&
                        layout->results.front()
                                .pieces.front().location.kind ==
                            LocationKind::Register;
                }
                if (!*register_result) continue;
                value.result_extension = machine::ExtensionKind::None;
                changed = true;
                continue;
            }
            const auto target = value.defs.size() == 1
                ? value.defs.front() : machine::Register{};
            if (target.kind != machine::RegisterKind::Virtual ||
                target.id >= count || uses[target.id] == 0 ||
                (target.mode.bits > 32 &&
                 !subtarget_.has_feature(Feature::Mips3))) {
                continue;
            }
            comparison.defs = {target};
            definitions[target.id] = &comparison;
            folded[source.id] = true;
            removed.back()[index] = true;
            changed = true;
        }
    }
    for (std::size_t block = 0; changed && block < function.blocks.size(); ++block) {
        const auto& code = function.blocks[block].instructions;
        for (std::size_t index = 0; index < code.size(); ++index)
            if (unread.contains(&code[index]) && std::ranges::any_of(code[index].uses, [&](auto use) {
                    return use.kind == machine::RegisterKind::Virtual && use.id < count && folded[use.id];
                })) removed[block][index] = true;
    }
    for (std::size_t block = 0; block < function.blocks.size(); ++block) {
        auto& instructions = function.blocks[block].instructions;
        if (std::find(removed[block].begin(), removed[block].end(),
                      true) == removed[block].end()) {
            continue;
        }
        std::vector<machine::Instruction> kept;
        kept.reserve(instructions.size());
        for (std::size_t index = 0; index < instructions.size();
             ++index) {
            if (!removed[block][index]) {
                kept.push_back(std::move(instructions[index]));
            }
        }
        instructions = std::move(kept);
    }
    return changed;
}

// The extension the instruction that defines a value establishes, as
// the emitter produces it.
MachineLowerer::KnownExtension MachineLowerer::known_extension(
    const machine::Instruction& definition,
    const std::vector<const machine::Instruction*>& definitions,
    unsigned depth, bool through_phi) const {
    KnownExtension known;
    if ((definition.kind != machine::InstructionKind::Target &&
         definition.kind != machine::InstructionKind::Call && definition.kind != machine::InstructionKind::Copy) ||
        definition.defs.size() != 1 || definition.patch || depth > 8) {
        return known;
    }
    const auto bits = definition.defs.front().mode.bits;
    const bool mips3 = subtarget_.has_feature(Feature::Mips3);
    const auto immediate = [&]() -> const machine::ImmediateOperand* {
        return definition.operands.size() == 2
            ? std::get_if<machine::ImmediateOperand>(
                  &definition.operands[1])
            : nullptr;
    };
    const auto input = [&](std::size_t index) {
        const auto value = definition.uses[index];
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= definitions.size() || !definitions[value.id]) {
            return KnownExtension{};
        }
        return known_extension(*definitions[value.id], definitions, depth + 1);
    };
    // A remainder is smaller in magnitude than its divisor. A
    // quotient already needed by another reader can leave the
    // remainder expressed as x - (x / y) * y.
    const auto remainder = [&](machine::Register divisor, bool sign) {
        if (!mips3 || bits != 64 || divisor.kind != machine::RegisterKind::Virtual ||
            divisor.id >= definitions.size() || !definitions[divisor.id]) return KnownExtension{};
        const auto* producer = definitions[divisor.id];
        auto bound = known_extension(*producer, definitions, depth + 1, true);
        if (sign) return KnownExtension{65, bound.sign};
        if (!producer->patch && producer->kind == machine::InstructionKind::Target &&
            producer->opcode == Opcode::Sext && producer->uses.size() == 1) {
            const auto narrow = producer->uses.front();
            if (narrow.kind == machine::RegisterKind::Virtual && narrow.id < definitions.size() &&
                definitions[narrow.id]) {
                const auto before = known_extension(*definitions[narrow.id], definitions, depth + 2, true);
                if (before.zero < narrow.mode.bits) bound = before;
            }
        }
        return KnownExtension{bound.zero, std::min(65U, bound.zero + 1)};
    };
    // The width normalize_integer() extends from, if it extends.
    const auto normal_width = [&](unsigned width) -> unsigned {
        if (width <= 8) return 8;
        if (width <= 16) return width == 16 ? 16 : 0;
        return width == 32 && mips3 ? 32 : 0;
    };
    // A whole integer parameter or call result of `type`, which the
    // emitter captures canonical.
    const auto captured = [&](hir::TypeId type) {
        if (naked_ || is_aggregate(hir_, type) || is_floating(hir_, type) ||
            type_bits(hir_, type) != bits) {
            return known;
        }
        const auto width = normal_width(bits);
        if (width == 32 ||
            (width != 0 && (is_signed_integer(hir_, type) ||
                            is_address_value(hir_, type)))) {
            known.sign = width;
        } else if (width != 0) {
            known.zero = width;
        }
        return known;
    };
    if (definition.kind == machine::InstructionKind::Copy) {
        const auto result = call_result_types_.find(definition.defs.front().id);
        if (result != call_result_types_.end()) {
            known = captured(result->second);
            known.sign = std::min(known.sign, known.zero + 1);
            return known;
        }
    }
    if (definition.source_parameter) {
        const auto& param = hir_.function(current_.source).parameters[*definition.source_parameter];
        if (param.mode == ParameterMode::In) known = captured(param.type);
        if (known.zero <= 64) known.sign = std::min(known.sign, known.zero + 1);
        return known;
    }
    if (definition.kind == machine::InstructionKind::Call) {
        const auto signature = hir::call_signature(
            hir_, definition.direct_callee, definition.call_signature);
        if (!signature || definition.result_slot ||
            definition.result_composition !=
                machine::ResultComposition::None) {
            return known;
        }
        known = captured(signature->result_type);
        if (known.zero <= 64) known.sign = std::min(known.sign, known.zero + 1);
        return known;
    }
    switch (decode_opcode(definition.opcode)) {
    case Opcode::Parameter: {
        const auto& entity = hir_.function(current_.source);
        const auto* index = definition.operands.empty()
            ? nullptr
            : std::get_if<machine::ImmediateOperand>(&definition.operands[0]);
        if (definition.input_projection || definition.parameter_memory ||
            !index || index->value >= entity.parameters.size() ||
            entity.parameters[index->value].mode != ParameterMode::In) {
            break;
        }
        known = captured(entity.parameters[index->value].type);
        break;
    }
    case Opcode::RspExtract:
        // MFC2 sign-extends the halfword. Unsigned extracts mask it.
        if (std::get<machine::ImmediateOperand>(definition.operands.back()).value) known.sign = 16;
        else known.zero = 16;
        break;
    case Opcode::LoadUnsigned:
    case Opcode::PointerLoadUnsigned:
    case Opcode::IndexedLoadUnsigned:
    case Opcode::GlobalLoadUnsigned:
        // LBU and LHU clear the bits above; LW sign-extends either way.
        if (bits <= 8) known.zero = 8;
        else if (bits <= 16) known.zero = 16;
        else if (bits <= 32) known.sign = 32;
        break;
    case Opcode::LoadSigned:
    case Opcode::PointerLoadSigned:
    case Opcode::IndexedLoadSigned:
    case Opcode::GlobalLoadSigned:
        if (bits <= 8) known.sign = 8;
        else if (bits <= 16) known.sign = 16;
        else if (bits <= 32) known.sign = 32;
        break;
    case Opcode::Fptoui:
    case Opcode::Fptosi:
        // Splitting the conversion normalizes a narrow GPR result
        // after the transfer from the FPU.
        if (bits == 8 || bits == 16) {
            if (definition.opcode == Opcode::Fptoui) known.zero = bits;
            else known.sign = bits;
        }
        break;
    case Opcode::UnalignedLoadSigned:
        // The high byte is read with LB before shifting and merging.
        if (bits <= 16) known.sign = bits;
        break;
    case Opcode::Zext:
    case Opcode::Sext: {
        if (definition.uses.empty()) break;
        const auto width = normal_width(definition.uses.front().mode.bits);
        if (width == 0) break;
        if (decode_opcode(definition.opcode) == Opcode::Zext) {
            known.zero = width;
        } else {
            known.sign = width;
        }
        break;
    }
    case Opcode::Trunc: {
        const auto width = normal_width(bits);
        if (width == 32) known.sign = 32;
        else if (width != 0) known.zero = width;
        break;
    }
    case Opcode::Phi: {
        if (!through_phi || definition.uses.empty()) break;
        // Price a free extension only when each edge already gets
        // its upper bits from a load, a literal, or an ABI capture.
        // A truncation could otherwise have used the join's mask.
        const auto already_extended = [&](machine::Register value) {
            if (value.kind != machine::RegisterKind::Virtual ||
                value.id >= definitions.size() || !definitions[value.id]) return false;
            const auto& producer = *definitions[value.id];
            if (producer.source_parameter) return true;
            switch (decode_opcode(producer.opcode)) {
            case Opcode::Parameter:
            case Opcode::Constant:
            case Opcode::LoadSigned:
            case Opcode::PointerLoadSigned:
            case Opcode::IndexedLoadSigned:
            case Opcode::GlobalLoadSigned:
            case Opcode::LoadUnsigned:
            case Opcode::PointerLoadUnsigned:
            case Opcode::IndexedLoadUnsigned:
            case Opcode::GlobalLoadUnsigned: return true;
            default: return false;
            }
        };
        if (!std::ranges::all_of(definition.uses, already_extended)) break;
        // Incoming copies preserve the bits every predecessor establishes.
        known = input(0);
        for (std::size_t i = 1; i < definition.uses.size(); ++i) {
            if (known.zero == 65 && known.sign == 65) break;
            const auto incoming = input(i);
            known.zero = std::max(known.zero, incoming.zero);
            known.sign = std::max(known.sign, incoming.sign);
        }
        break;
    }
    case Opcode::Reinterpret:
        if (definition.uses.size() == 1 &&
            definition.uses.front().kind ==
                machine::RegisterKind::Virtual &&
            definition.uses.front().id < definitions.size() &&
            definitions[definition.uses.front().id]) {
            return known_extension(
                *definitions[definition.uses.front().id], definitions,
                depth + 1);
        }
        break;
    case Opcode::And:
    case Opcode::Or:
    case Opcode::Xor: {
        KnownExtension right;
        if (const auto* literal = immediate();
            literal && literal->high == 0 && literal->value <= 0xffffU) {
            right = KnownExtension::constant(literal->value);
        } else if (definition.uses.size() == 2) {
            right = input(1);
        } else {
            break;
        }
        return KnownExtension::bitwise(input(0), right, definition.opcode == Opcode::And);
    }
    case Opcode::Srem:
    case Opcode::Urem:
        // A remainder's magnitude is bounded by the dividend. A
        // nonnegative dividend also makes the signed remainder
        // nonnegative. Leave the sign bit of a MIPS III word clear
        // before claiming zeroes in the rest of its register.
        if (!definition.uses.empty() && (bits == 32 || (bits == 64 && mips3))) {
            const auto dividend = input(0);
            if (definition.uses.size() == 2)
                known = remainder(definition.uses[1], definition.opcode == Opcode::Srem);
            if (dividend.zero < bits) known.zero = std::min(known.zero, dividend.zero);
        }
        break;
    case Opcode::ShrU:
        if (const auto* amount = immediate();
            amount && amount->value >= 1 && amount->value < bits &&
            (bits == 32 || (bits == 64 && mips3))) {
            const auto shifted = static_cast<unsigned>(amount->value);
            known.zero = std::max(1U + shifted, std::min<unsigned>(bits, input(0).zero)) - shifted;
        } else if (bits == 32 && mips3) {
            known.sign = 32;
        }
        break;
    case Opcode::ShrS:
        if (const auto* amount = immediate();
            amount && amount->value < bits &&
            (bits == 32 || (bits == 64 && mips3))) {
            known.sign = bits - static_cast<unsigned>(amount->value);
        } else if (bits == 32 && mips3) {
            known.sign = 32;
        }
        break;
    case Opcode::Iszero:
    case Opcode::Fiszero:
        known.zero = 1;
        break;
    case Opcode::Constant:
        // LI materializes a word sign-extended (load_immediate), and a
        // wider constant is held whole.
        if (const auto* value = definition.operands.empty()
                ? nullptr
                : std::get_if<machine::ImmediateOperand>(&definition.operands.front());
            value && bits <= 64) {
            const auto held = bits > 32
                ? value->value
                : static_cast<std::uint64_t>(static_cast<std::int64_t>(
                      static_cast<std::int32_t>(static_cast<std::uint32_t>(value->value))));
            known = KnownExtension::constant(held);
        }
        break;
    case Opcode::GlobalAddress:
    case Opcode::LabelAddress:
    case Opcode::StackAddress:
    case Opcode::IncomingAddress:
    case Opcode::IndexedAddress:
        if (bits == 32 && mips3 && hir_.address_bits == 32) known.sign = 32;
        break;
    case Opcode::Sub: {
        if (bits == 32 && mips3) known.sign = 32;
        if (bits != 64 || !mips3 || definition.uses.size() != 2) break;
        const auto binary = [&](machine::Register reg) -> const machine::Instruction* {
            if (reg.kind != machine::RegisterKind::Virtual || reg.mode.bits != bits ||
                reg.id >= definitions.size()) return nullptr;
            const auto* op = definitions[reg.id];
            return op && !op->patch && op->kind == machine::InstructionKind::Target &&
                op->uses.size() == 2 && op->defs.size() == 1 ? op : nullptr;
        };
        const auto* product = binary(definition.uses[1]);
        if (!product || product->opcode != Opcode::Mul) break;
        for (unsigned side : {0U, 1U}) {
            const auto* quotient = binary(product->uses[side]);
            if (!quotient || (quotient->opcode != Opcode::Sdiv && quotient->opcode != Opcode::Udiv) ||
                quotient->uses[0] != definition.uses[0] ||
                quotient->uses[1] != product->uses[1 - side]) continue;
            known = remainder(quotient->uses[1], quotient->opcode == Opcode::Sdiv);
            break;
        }
        break;
    }
    case Opcode::Add:
    case Opcode::Neg:
    case Opcode::Shl:
    case Opcode::Mul:
    case Opcode::MoveFromLo:
    case Opcode::MoveFromHi:
        // MIPS III word operations sign-extend their 32-bit results,
        // HI and LO included.
        if (bits == 32 && mips3) known.sign = 32;
        break;
    default: {
        const auto opcode = decode_opcode(definition.opcode);
        if ((opcode >= Opcode::CmpEq && opcode <= Opcode::CmpUge) ||
            (opcode >= Opcode::FcmpEq && opcode <= Opcode::FcmpGe)) {
            known.zero = 1;
        }
        break;
    }
    }
    if (known.zero <= 64) known.sign = std::min(known.sign, known.zero + 1);
    return known;
}

// A resolved call can use the extension of a byte or halfword result
// matching its signedness. Publish it only when every normal return
// places one proven value in v0 and there are no tail transfers.
unsigned MachineLowerer::narrow_result_width(const machine::Function& function) const {
    const auto& entity = hir_.function(function.source);
    const auto& type = hir_.type(entity.result_type);
    if (type.kind != hir::Type::Kind::Builtin ||
        (type.builtin != BuiltinType::U8 && type.builtin != BuiltinType::U16 &&
         type.builtin != BuiltinType::I8 && type.builtin != BuiltinType::I16) ||
        !private_clobbers(entity)) {
        return 64;
    }
    using Kind = machine::InstructionKind;
    std::vector<const machine::Instruction*> definitions(function.virtual_registers.size());
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.must_tail || instruction.tail_transfer) return 64;
            for (const auto reg : instruction.defs) {
                if (reg.kind == machine::RegisterKind::Virtual) definitions[reg.id] = &instruction;
            }
        }
    }
    const auto mode = type_bits(hir_, entity.result_type) == 8 ? machine::i8 : machine::i16;
    const bool sign = is_signed_integer(hir_, entity.result_type);
    const auto result = machine::Register::physical_register({2}, mode);
    unsigned widest = 0;
    bool returns = false;
    for (const auto& block : function.blocks) {
        if (block.instructions.empty() || block.instructions.back().kind != Kind::Return) continue;
        const auto& returned = block.instructions.back().uses;
        if (block.instructions.size() < 2 || returned.size() != 1 ||
            returned.front() != result) return 64;
        const auto& copy = block.instructions[block.instructions.size() - 2];
        if (copy.kind != Kind::Copy || copy.defs.size() != 1 ||
            copy.defs.front() != result || copy.uses.size() != 1) {
            return 64;
        }
        const auto source = copy.uses.front();
        if (source.kind != machine::RegisterKind::Virtual ||
            function.virtual_register_classes[source.id] != machine::VirtualRegisterClass::Integer) return 64;
        const auto* definition = definitions[source.id];
        if (!definition) return 64;
        const auto extension = known_extension(*definition, definitions);
        widest = std::max(widest, sign ? extension.sign : extension.zero);
        if (widest > mode.bits) return 64;
        returns = true;
    }
    return returns ? widest : 64;
}

// The bits of each integer value's register that some reader observes,
// found backward from the readers; a mask or extension whose changes
// fall outside them becomes a copy. A MIPS III register holds a word
// sign-extended, so a reader of the whole register observes its upper
// half too. Only readers decide, never what a definition is known to
// hold, so this composes with the known-extension folds.
bool MachineLowerer::fold_undemanded_bits(machine::Function& function) {
    if (!options_.machine_combine) return false;
    const auto count = function.virtual_registers.size();
    const bool mips3 = subtarget_.has_feature(Feature::Mips3);
    const std::uint64_t all = mips3 ? ~std::uint64_t{0} : 0xffffffffU;
    const auto low = [](unsigned bits) {
        return bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1;
    };
    const auto integer = [&](machine::Register value) {
        return value.kind == machine::RegisterKind::Virtual && value.id < count &&
            function.virtual_register_classes[value.id] ==
                machine::VirtualRegisterClass::Integer &&
            value.mode.bits <= (mips3 ? 64U : 32U);
    };
    // The width an extension or truncation of `bits` acts on, as
    // normalize_integer() emits it, or 0.
    const auto normal = [&](unsigned bits) -> unsigned {
        if (bits <= 8) return 8;
        if (bits == 16) return 16;
        return bits == 32 && mips3 ? 32 : 0;
    };
    // The source bits behind `wanted` result bits when the result
    // copies the low `width` bits and fills the rest with zeros or with
    // copies of bit `width - 1`.
    const auto extended = [&](std::uint64_t wanted, unsigned width, bool sign) {
        auto source = wanted & low(width);
        if (sign && (wanted & ~low(width)) != 0) source |= std::uint64_t{1} << (width - 1);
        return source;
    };
    std::vector<std::uint64_t> demand(count);
    std::vector<const machine::ImmediateOperand*> constants(count);
    for (const auto& block : function.blocks)
        for (const auto& instruction : block.instructions)
            if (instruction.opcode == Opcode::Constant && !instruction.patch && instruction.defs.size() == 1 &&
                integer(instruction.defs.front()))
                constants[instruction.defs.front().id] =
                    std::get_if<machine::ImmediateOperand>(&instruction.operands.back());
    const auto observed = [&](const machine::Instruction& instruction,
                              std::size_t index) -> std::uint64_t {
        const auto use = instruction.uses[index];
        const auto def = instruction.defs.size() == 1 ? instruction.defs.front()
                                                      : machine::Register{};
        const auto wanted = integer(def) ? demand[def.id] : all;
        if (instruction.kind != machine::InstructionKind::Target || instruction.patch) {
            return all;
        }
        const auto opcode = decode_opcode(instruction.opcode);
        const auto* immediate = instruction.operands.size() == 2
            ? std::get_if<machine::ImmediateOperand>(&instruction.operands[1])
            : nullptr;
        switch (opcode) {
        case Opcode::Freinterpret:
            // MTC1 reads only the low word of a GPR.
            if (use.mode.bits == 32 && def.mode.bits == 32 &&
                def.kind == machine::RegisterKind::Virtual &&
                function.virtual_register_classes[def.id] == machine::VirtualRegisterClass::Floating)
                return low(32);
            return all;
        case Opcode::Machine: {
            // Word transfers ignore the high half. A memory operand
            // still needs a canonical address, even in 32-bit mode.
            const auto& form = subtarget_.target().instructions.at(
                std::get<machine::ImmediateOperand>(instruction.operands.front()).value);
            const auto mnemonic = form.assembly_mnemonic;
            if (index == 0 && (mnemonic == "mtc0" || mnemonic == "mtc1" ||
                               mnemonic == "ctc1")) return low(32);
            return all;
        }
        case Opcode::Store:
        case Opcode::GlobalStore:
            return index == 0 ? low(use.mode.bits) : all;
        case Opcode::PointerStore:
            return index == 1 ? low(use.mode.bits) : all;
        case Opcode::Sext:
        case Opcode::Zext: {
            const auto width = normal(use.mode.bits);
            return width ? extended(wanted, width, opcode == Opcode::Sext) : all;
        }
        case Opcode::Trunc: {
            const auto width = normal(def.mode.bits);
            return width ? extended(wanted, width, width == 32) : all;
        }
        case Opcode::And:
            return immediate && immediate->high == 0 ? wanted & immediate->value : wanted;
        case Opcode::Rotl:
        case Opcode::Rotr:
        case Opcode::ShrU:
        case Opcode::ShrS:
            // A variable count is read modulo the width.
            return index == 1 ? low(def.mode.bits == 64 ? 6 : 5) : all;
        case Opcode::Shl: {
            if (index == 1 && !constants[use.id]) return low(def.mode.bits == 64 ? 6 : 5);
            // SLL reads any register and extends the sign of its word.
            const auto* amount = instruction.uses.size() == 2 && integer(instruction.uses[1])
                ? constants[instruction.uses[1].id] : immediate;
            const auto bits = def.mode.bits;
            if (index != 0 || !amount || amount->high != 0 || amount->value >= bits || (bits != 32 && bits != 64))
                return all;
            return extended(wanted, bits, bits == 32) >> amount->value;
        }
        case Opcode::Or:
        case Opcode::Xor:
        case Opcode::Reinterpret:
        case Opcode::Phi:
            return wanted;
        default:
            return all;
        }
    };
    for (bool grew = true; grew;) {
        grew = false;
        for (auto block = function.blocks.rbegin(); block != function.blocks.rend(); ++block) {
            for (auto instruction = block->instructions.rbegin();
                 instruction != block->instructions.rend(); ++instruction) {
                for (std::size_t index = 0; index < instruction->uses.size(); ++index) {
                    const auto use = instruction->uses[index];
                    if (!integer(use)) continue;
                    const auto need = demand[use.id] | observed(*instruction, index);
                    if (need != demand[use.id]) {
                        demand[use.id] = need;
                        grew = true;
                    }
                }
            }
        }
    }
    // Registers whose bits outside the demand change, at first those of
    // the operations removed. A variable of theirs would read wrong.
    std::vector<bool> affected(count);
    const auto affects = [&](const machine::Instruction& instruction) {
        bool grew = false;
        for (const auto def : instruction.defs) {
            if (!integer(def) || affected[def.id] || !(low(def.mode.bits) & ~demand[def.id])) continue;
            affected[def.id] = grew = true;
        }
        return grew;
    };
    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.kind != machine::InstructionKind::Target ||
                instruction.patch || instruction.has_side_effects ||
                instruction.uses.size() != 1 || instruction.defs.size() != 1 ||
                !integer(instruction.defs.front()) || !integer(instruction.uses.front())) {
                continue;
            }
            const auto opcode = decode_opcode(instruction.opcode);
            const auto wanted = demand[instruction.defs.front().id];
            // The bits the operation may change.
            std::uint64_t changes = all;
            if (opcode == Opcode::And && instruction.operands.size() == 2) {
                const auto* mask =
                    std::get_if<machine::ImmediateOperand>(&instruction.operands[1]);
                if (mask && mask->high == 0) changes = ~mask->value;
            } else if (opcode == Opcode::Sext || opcode == Opcode::Zext) {
                if (const auto width = normal(instruction.uses.front().mode.bits)) {
                    changes = ~low(width);
                }
            } else if (opcode == Opcode::Trunc) {
                if (const auto width = normal(instruction.defs.front().mode.bits)) {
                    changes = ~low(width);
                }
            } else {
                continue;
            }
            if (wanted == 0 || (wanted & changes & all) != 0) continue;
            instruction.opcode = Opcode::Reinterpret;
            instruction.operands = {machine::RegisterOperand{instruction.uses.front()}};
            changed = true;
            (void)affects(instruction);
        }
    }
    if (changed && !function.debug_states.empty()) {
        for (bool grew = true; grew;) {
            grew = false;
            for (const auto& block : function.blocks)
                for (const auto& instruction : block.instructions)
                    if (std::ranges::any_of(instruction.uses, [&](auto use) { return integer(use) && affected[use.id]; }))
                        grew |= affects(instruction);
        }
        native::discard_debug_values(function, affected);
    }
    return changed;
}

// A sign extension of the top bits of a word that a right shift brought
// down is one arithmetic shift of the word.
bool MachineLowerer::fold_extended_shifts(machine::Function& function) {
    if (!options_.machine_combine) return false;
    const auto count = function.virtual_registers.size();
    std::vector<const machine::Instruction*> definitions(count);
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto definition : instruction.defs) {
                if (definition.kind == machine::RegisterKind::Virtual &&
                    definition.id < count) {
                    definitions[definition.id] = &instruction;
                }
            }
        }
    }
    const auto definition_of = [&](machine::Register value)
        -> const machine::Instruction* {
        if (value.kind != machine::RegisterKind::Virtual || value.id >= count) {
            return nullptr;
        }
        auto* found = definitions[value.id];
        // Copies keep the bits.
        while (found && found->kind == machine::InstructionKind::Target &&
               decode_opcode(found->opcode) == Opcode::Reinterpret &&
               found->uses.size() == 1 &&
               found->uses.front().kind == machine::RegisterKind::Virtual &&
               found->uses.front().id < count) {
            found = definitions[found->uses.front().id];
        }
        return found;
    };
    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.kind != machine::InstructionKind::Target ||
                decode_opcode(instruction.opcode) != Opcode::Sext ||
                instruction.uses.size() != 1 || instruction.defs.size() != 1 ||
                instruction.patch || instruction.defs.front().mode.bits != 32) {
                continue;
            }
            const auto width = instruction.uses.front().mode.bits;
            const auto* shift = definition_of(instruction.uses.front());
            const auto* amount = shift && shift->operands.size() == 2
                ? std::get_if<machine::ImmediateOperand>(&shift->operands[1])
                : nullptr;
            if ((width != 8 && width != 16) || !shift || !amount ||
                shift->kind != machine::InstructionKind::Target ||
                (decode_opcode(shift->opcode) != Opcode::ShrU &&
                 decode_opcode(shift->opcode) != Opcode::ShrS) ||
                shift->uses.size() != 1 || shift->defs.front().mode.bits != 32 ||
                amount->value + width != 32) {
                continue;
            }
            const auto source = shift->uses.front();
            instruction.opcode = Opcode::ShrS;
            instruction.uses = {source};
            instruction.operands = {register_operand(source),
                                    immediate_operand(amount->value, 0, machine::i32)};
            changed = true;
        }
    }
    return changed;
}

// A narrow sign extension without SEB or SEH becomes its two shifts,
// which scheduling and delay slots may then place apart.
bool MachineLowerer::split_sign_extensions(machine::Function& function) {
    if (!options_.machine_combine || selects_sign_extension(subtarget_)) {
        return false;
    }
    bool changed = false;
    for (auto& block : function.blocks) {
        std::vector<machine::Instruction> split;
        split.reserve(block.instructions.size());
        for (auto& instruction : block.instructions) {
            const auto source = instruction.uses.empty()
                ? machine::Register{} : instruction.uses.front();
            const auto bits = source.mode.bits;
            if (instruction.kind != machine::InstructionKind::Target ||
                decode_opcode(instruction.opcode) != Opcode::Sext ||
                instruction.uses.size() != 1 || instruction.defs.size() != 1 ||
                instruction.patch || (bits != 8 && bits != 16) ||
                instruction.defs.front().mode.bits > 32 ||
                source.kind != machine::RegisterKind::Virtual ||
                instruction.defs.front().kind != machine::RegisterKind::Virtual) {
                split.push_back(std::move(instruction));
                continue;
            }
            const auto amount = 32U - bits;
            const auto shifted = create_integer_temporary(
                function, machine::i32, instruction.location, "sign.shift");
            auto left = shift_instruction(Opcode::Shl, shifted, source, amount,
                                          instruction.location);
            auto right = shift_instruction(Opcode::ShrS, instruction.defs.front(),
                                           shifted, amount, instruction.location);
            left.inline_site = right.inline_site = instruction.inline_site;
            left.take_debug_place(instruction);
            right.take_debug_place(instruction);
            // The first shift is preparation. It can fill a delay
            // before earlier statements have updated their variables.
            if (!left.inline_site && !left.location.inline_origin) left.location = {};
            split.push_back(std::move(left));
            split.push_back(std::move(right));
            changed = true;
        }
        block.instructions = std::move(split);
    }
    return changed;
}

// An extension, mask, or truncation whose source already holds the
// bits it would produce, or whose result only narrow stores read,
// becomes a copy that allocation can coalesce.
bool MachineLowerer::fold_narrow_extensions(machine::Function& function) {
    if (!options_.machine_combine) return false;
    const auto count = function.virtual_registers.size();
    std::vector<const machine::Instruction*> definitions(count);
    // Whether every reader of a value only stores its low bits, and
    // the widest store.
    std::vector<bool> stored_only(count, true);
    std::vector<unsigned> stored_bits(count);
    // Whether every reader of a value is a return, a call, or a copy to
    // a fixed register, which read its register as an ABI piece.
    std::vector<bool> boundary_only(count, true);
    // Readers that convert an extended word can take its bits in an FPR.
    std::vector<bool> converts_to_float(count), other_reads(count);
    std::vector<unsigned> reads(count);
    const auto boundary_reader = [](const machine::Instruction& value) {
        return value.kind == machine::InstructionKind::Call ||
            (value.kind == machine::InstructionKind::Return &&
             value.result_composition == machine::ResultComposition::None) ||
            (value.kind == machine::InstructionKind::Copy && value.defs.size() == 1 &&
             value.defs.front().kind == machine::RegisterKind::Physical &&
             !value.has_side_effects);
    };
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& definition : instruction.defs) {
                if (definition.kind == machine::RegisterKind::Virtual &&
                    definition.id < count) {
                    definitions[definition.id] = &instruction;
                }
            }
            const auto opcode = decode_opcode(instruction.opcode);
            const bool boundary = boundary_reader(instruction);
            const bool conversion = instruction.kind == machine::InstructionKind::Target &&
                opcode == Opcode::Sitofp && instruction.uses.size() == 1;
            const bool store =
                instruction.kind == machine::InstructionKind::Target &&
                (opcode == Opcode::Store || opcode == Opcode::PointerStore ||
                 opcode == Opcode::GlobalStore);
            for (std::size_t index = 0; index < instruction.uses.size();
                 ++index) {
                const auto use = instruction.uses[index];
                if (use.kind != machine::RegisterKind::Virtual ||
                    use.id >= count) {
                    continue;
                }
                ++reads[use.id];
                if (!boundary) boundary_only[use.id] = false;
                if (conversion) converts_to_float[use.id] = true;
                else other_reads[use.id] = true;
                // A pointer store's address comes first.
                const bool value_operand = store &&
                    (opcode == Opcode::PointerStore ? index == 1
                                                    : index == 0);
                if (!value_operand) {
                    stored_only[use.id] = false;
                } else {
                    stored_bits[use.id] =
                        std::max<unsigned>(stored_bits[use.id],
                                           use.mode.bits);
                }
            }
            for (const auto& operand : instruction.operands) {
                const auto* reg =
                    std::get_if<machine::RegisterOperand>(&operand);
                if (reg && instruction.opcode == Opcode::Phi &&
                    reg->value.kind == machine::RegisterKind::Virtual &&
                    reg->value.id < count) {
                    stored_only[reg->value.id] = false;
                    boundary_only[reg->value.id] = false;
                    other_reads[reg->value.id] = true;
                }
            }
            for (const auto use : instruction.live_across_call) {
                if (use.kind == machine::RegisterKind::Virtual && use.id < count) {
                    other_reads[use.id] = true;
                    ++reads[use.id];
                }
            }
        }
    }
    const auto integer = [&](machine::Register value) {
        return value.kind == machine::RegisterKind::Virtual &&
            value.id < count &&
            function.virtual_register_classes[value.id] ==
                machine::VirtualRegisterClass::Integer &&
            (value.mode.bits <= 32 ||
             (value.mode.bits <= 64 &&
              subtarget_.has_feature(Feature::Mips3)));
    };
    // The entire single-use truth tree can produce words. Widen the
    // inputs too so a PHI edge never needs a copy between modes.
    const auto merged_truth = [&](auto&& proves_truth, machine::Register value,
                                  std::vector<machine::Register>& tree) -> bool {
        if (tree.size() == 32 || !integer(value) || value.mode != machine::i8 ||
            !definitions[value.id] || reads[value.id] != 1) {
            return false;
        }
        tree.push_back(value);
        const auto& definition = *definitions[value.id];
        const auto opcode = decode_opcode(definition.opcode);
        if (opcode == Opcode::Phi) {
            return !definition.uses.empty() &&
                std::ranges::all_of(definition.uses, [&](machine::Register incoming) {
                    return proves_truth(proves_truth, incoming, tree);
                });
        }
        return (opcode == Opcode::Constant || opcode == Opcode::Iszero ||
                opcode == Opcode::Fiszero ||
                (opcode >= Opcode::CmpEq && opcode <= Opcode::CmpUge) ||
                (opcode >= Opcode::FcmpEq && opcode <= Opcode::FcmpGe)) &&
            known_extension(definition, definitions).zero <= 1;
    };
    std::vector<std::pair<machine::Instruction*, machine::Register>> folded;
    std::unordered_map<std::uint32_t, machine::Register> widened_truths;
    std::vector<bool> absorbed(count);
    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            const auto opcode = decode_opcode(instruction.opcode);
            // Variable shifts read only the low five (word) or six
            // (doubleword) bits of their amount, so a mask that keeps
            // them is redundant.
            if (instruction.kind == machine::InstructionKind::Target &&
                (opcode == Opcode::Shl || opcode == Opcode::ShrS ||
                 opcode == Opcode::ShrU) &&
                instruction.uses.size() == 2 &&
                instruction.operands.size() == 2 &&
                std::holds_alternative<machine::RegisterOperand>(
                    instruction.operands[1]) &&
                integer(instruction.uses[0])) {
                const auto amount = instruction.uses[1];
                const auto* mask_definition =
                    amount.kind == machine::RegisterKind::Virtual &&
                            amount.id < count
                        ? definitions[amount.id]
                        : nullptr;
                const std::uint64_t used =
                    instruction.uses[0].mode.bits > 32 ? 63U : 31U;
                const auto* mask =
                    mask_definition &&
                            mask_definition->kind ==
                                machine::InstructionKind::Target &&
                            decode_opcode(mask_definition->opcode) ==
                                Opcode::And &&
                            mask_definition->uses.size() == 1 &&
                            mask_definition->operands.size() == 2
                        ? std::get_if<machine::ImmediateOperand>(
                              &mask_definition->operands[1])
                        : nullptr;
                if (mask && (mask->value & used) == used &&
                    mask_definition->uses.front().mode == amount.mode) {
                    const auto unmasked = mask_definition->uses.front();
                    instruction.uses[1] = unmasked;
                    instruction.operands[1] =
                        machine::RegisterOperand{unmasked};
                    changed = true;
                }
                continue;
            }
            if (instruction.kind != machine::InstructionKind::Target ||
                instruction.uses.size() != 1 ||
                instruction.defs.size() != 1 || instruction.patch ||
                (opcode != Opcode::Zext && opcode != Opcode::Sext &&
                 opcode != Opcode::Trunc && opcode != Opcode::And)) {
                continue;
            }
            const auto source = instruction.uses.front();
            const auto target = instruction.defs.front();
            if (!integer(source) || !integer(target) ||
                !definitions[source.id]) {
                continue;
            }
            // Keep the join proof local. ABI promotion has its own
            // edge constraints.
            const bool through_phi = options_.optimize_for == OptimizationGoal::Speed &&
                (opcode == Opcode::Zext || opcode == Opcode::Sext) &&
                (source.mode.bits == 8 || source.mode.bits == 16) &&
                !boundary_only[target.id];
            const auto known = known_extension(*definitions[source.id], definitions,
                                               0, through_phi);
            bool redundant = false;
            auto replacement = source;
            if (opcode == Opcode::Zext || opcode == Opcode::Sext) {
                const auto width = source.mode.bits;
                const unsigned normal = width <= 8 ? 8
                    : width == 16 ? 16
                    : width == 32 && subtarget_.has_feature(Feature::Mips3)
                        ? 32 : 0;
                redundant = normal != 0 &&
                    (opcode == Opcode::Zext ? known.zero <= normal
                                            : known.sign <= normal);
                // A byte or halfword truncation clears the high bits.
                // A signed reader can bypass it when the original
                // register already holds the sign extension.
                const auto& producer = *definitions[source.id];
                if (!redundant && opcode == Opcode::Sext && (width == 8 || width == 16) &&
                    producer.kind == machine::InstructionKind::Target &&
                    producer.opcode == Opcode::Trunc && !producer.patch &&
                    producer.uses.size() == 1) {
                    const auto original = producer.uses.front();
                    if (integer(original) && definitions[original.id] &&
                        known_extension(*definitions[original.id], definitions).sign <= width) {
                        replacement = original;
                        redundant = true;
                    }
                }
                if (opcode == Opcode::Zext && width == 8 &&
                    target.mode == machine::i32 && reads[source.id] == 1 &&
                    definitions[source.id]->opcode == Opcode::Phi) {
                    std::vector<machine::Register> tree;
                    if (merged_truth(merged_truth, source, tree)) {
                        widened_truths.emplace(source.id, target);
                        for (auto value : std::span(tree).subspan(1)) {
                            value.mode = machine::i32;
                            widened_truths.emplace(value.id, value);
                            function.virtual_registers[value.id] = machine::i32;
                        }
                        absorbed[target.id] = true;
                    }
                }
            } else if (opcode == Opcode::And) {
                const auto* mask = instruction.operands.size() == 2
                    ? std::get_if<machine::ImmediateOperand>(
                          &instruction.operands[1])
                    : nullptr;
                redundant = mask && mask->high == 0 &&
                    std::has_single_bit(mask->value + 1) &&
                    known.zero <= static_cast<unsigned>(
                                      std::bit_width(mask->value));
            } else {
                const auto width = target.mode.bits;
                const bool canonical = width == 32
                    ? known.sign <= 32 || !subtarget_.has_feature(Feature::Mips3)
                    : (width == 8 || width == 16) && known.zero <= width;
                redundant = canonical ||
                    (stored_only[target.id] && stored_bits[target.id] != 0 &&
                     stored_bits[target.id] <= width);
            }
            // A widened truth tree already defines the word result.
            // Leave its extension intact for the removal below.
            if (redundant && !absorbed[target.id]) {
                folded.emplace_back(&instruction, replacement);
            }
        }
    }
    // A boundary reader takes the source of an extension that its ABI
    // piece promotes anyway. A word used only to convert to float
    // transfers directly from the already extended register.
    std::unordered_map<std::uint32_t, machine::Register> promoted;
    for (const auto& [instruction, source] : folded) {
        const auto opcode = decode_opcode(instruction->opcode);
        const auto target = instruction->defs.front();
        instruction->uses.front() = source;
        instruction->opcode = Opcode::Reinterpret;
        if (opcode == Opcode::Sext || opcode == Opcode::Zext) {
            if (boundary_only[target.id]) {
                promoted.emplace(target.id, source);
            } else if (source.mode.bits < 32 && target.mode == machine::i32 &&
                       converts_to_float[target.id] && !other_reads[target.id]) {
                instruction->opcode = Opcode::Freinterpret;
                function.virtual_register_classes[target.id] =
                    machine::VirtualRegisterClass::Floating;
            }
        }
        instruction->operands = {machine::RegisterOperand{source}};
    }
    if (!promoted.empty() || !widened_truths.empty()) {
        const auto source = [&](machine::Register value) {
            const auto found = value.kind == machine::RegisterKind::Virtual
                ? promoted.find(value.id) : promoted.end();
            return found == promoted.end() ? value : found->second;
        };
        const auto widened = [&](machine::Register& value) {
            if (value.kind != machine::RegisterKind::Virtual) return;
            if (const auto found = widened_truths.find(value.id);
                found != widened_truths.end()) {
                value = found->second;
            }
        };
        for (auto& block : function.blocks) {
            for (auto& instruction : block.instructions) {
                if (!widened_truths.empty()) {
                    for (auto& definition : instruction.defs) widened(definition);
                    for (auto& use : instruction.uses) widened(use);
                    for (auto& operand : instruction.operands) {
                        if (auto* reg = std::get_if<machine::RegisterOperand>(&operand))
                            widened(reg->value);
                    }
                }
                if (!boundary_reader(instruction)) continue;
                for (auto& use : instruction.uses) use = source(use);
                for (auto& operand : instruction.operands) {
                    if (auto* reg = std::get_if<machine::RegisterOperand>(&operand))
                        reg->value = source(reg->value);
                }
            }
            std::erase_if(block.instructions, [&](const machine::Instruction& value) {
                return value.defs.size() == 1 &&
                    value.defs.front().kind == machine::RegisterKind::Virtual &&
                    (promoted.contains(value.defs.front().id) ||
                     (value.opcode == Opcode::Zext && absorbed[value.defs.front().id]));
            });
        }
    }
    // A hard-bound read is observable. Fuse it only with its
    // immediately following store, keeping the physical use there.
    if (!naked_ && !hard_slots_.empty()) {
        for (auto& block : function.blocks) {
            auto& code = block.instructions;
            for (std::size_t i = 1; i < code.size(); ++i) {
                const auto& read = code[i - 1];
                auto& store = code[i];
                if (read.kind != machine::InstructionKind::Copy || !read.has_side_effects ||
                    read.uses.size() != 1 || read.defs.size() != 1 ||
                    store.kind != machine::InstructionKind::Target || store.patch ||
                    (store.opcode != Opcode::Store && store.opcode != Opcode::PointerStore &&
                     store.opcode != Opcode::GlobalStore) || store.uses.empty()) continue;
                const auto reg = read.uses.front();
                const auto value = read.defs.front();
                if (reg.kind != machine::RegisterKind::Physical || (reg.id != 29 && reg.id != 30) ||
                    value.kind != machine::RegisterKind::Virtual || reg.mode != value.mode ||
                    reads[value.id] != 1 || store.uses.back() != value) continue;
                store.uses.back() = reg;
                for (auto& operand : store.operands) {
                    auto* source = std::get_if<machine::RegisterOperand>(&operand);
                    if (source && source->value == value) source->value = reg;
                }
                store.has_side_effects = true;
                code.erase(code.begin() + static_cast<std::ptrdiff_t>(i - 1));
                changed = true;
            }
        }
    }
    return changed || !folded.empty() || !widened_truths.empty();
}

} // namespace detail

} // namespace cross::mips
