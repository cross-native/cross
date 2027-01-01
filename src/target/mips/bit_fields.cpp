// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/known_extension.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

bool MachineLowerer::select_atomic_adds(machine::Function& function) {
    if (!options_.machine_combine || !subtarget_.has_feature(Feature::OcteonPlus))
        return false;
    std::vector<bool> used(function.virtual_registers.size());
    const auto read = [&](machine::Register value) {
        if (value.kind == machine::RegisterKind::Virtual && value.id < used.size())
            used[value.id] = true;
    };
    machine::for_each_instruction(function, [&](const machine::Instruction& instruction) {
        for (const auto reg : instruction.uses) read(reg);
        for (const auto reg : instruction.live_across_call) read(reg);
        for (const auto& operand : instruction.operands) {
            if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand))
                read(reg->value);
        }
    });
    bool changed = false;
    const auto select = [&](machine::Instruction& instruction) {
        if (instruction.opcode != Opcode::AtomicFetchAdd) return;
        for (const auto result : instruction.defs) {
            if (result.kind != machine::RegisterKind::Virtual || used[result.id])
                return;
        }
        const auto& meta = std::get<machine::ImmediateOperand>(instruction.operands.back());
        const bool wide = meta.value == 64;
        using I = Instruction;
        if (!favors(subtarget_, wide ? I::Saad : I::Saa,
                   {wide ? I::Lld : I::Ll, wide ? I::Daddu : I::Addu,
                    wide ? I::Scd : I::Sc, I::Beq})) return;
        instruction.opcode = Opcode::AtomicAddDiscard;
        instruction.defs.clear();
        changed = true;
    };
    for (auto& block : function.blocks)
        for (auto& instruction : block.instructions)
            select(instruction);
    return changed;
}

// Release 2 bit fields (-fmachine-combine): a mask of a right shift, a
// right shift of a left shift, or a mask too wide for ANDI becomes an
// Extract (EXT, DEXT); an OR of a base whose field a mask clears with a
// value shifted into exactly that field becomes an Insert (INS, DINS).
// Masks, shifts, and constants that only the combined operation read
// die.
bool MachineLowerer::select_bit_fields(machine::Function& function, bool split_inserts) {
    if (!options_.machine_combine) return false;
    const bool words = !split_inserts && selects_bit_fields(subtarget_, 32);
    const bool doublewords = selects_bit_fields(subtarget_, 64);
    const bool octeon = !split_inserts && options_.machine_dce &&
        subtarget_.has_feature(Feature::Octeon);
    const bool macc = !naked_ && !split_inserts && options_.machine_dce &&
        (subtarget_.has_feature(Feature::Vr41Macc) ||
         subtarget_.has_feature(Feature::Vr54Macc));
    if (!words && !doublewords && !octeon && !macc) return false;
    const auto count = function.virtual_registers.size();
    std::vector<machine::Instruction*> definitions(count);
    std::vector<unsigned> uses(count);
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            for (const auto definition : instruction.defs) {
                if (definition.kind == machine::RegisterKind::Virtual &&
                    definition.id < count) {
                    definitions[definition.id] = &instruction;
                }
            }
            for (const auto use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < count) {
                    ++uses[use.id];
                }
            }
            for (const auto live : instruction.live_across_call) {
                if (live.kind == machine::RegisterKind::Virtual &&
                    live.id < count) {
                    ++uses[live.id];
                }
            }
        }
    }
    const auto integer = [&](machine::Register value, unsigned bits) {
        return value.kind == machine::RegisterKind::Virtual &&
            value.id < count && value.mode.bits == bits &&
            function.virtual_register_classes[value.id] ==
                machine::VirtualRegisterClass::Integer;
    };
    const auto low_mask = [](unsigned width) {
        return width >= 64 ? ~std::uint64_t{0}
                           : (std::uint64_t{1} << width) - 1U;
    };
    // The defining operation of a value that only one reader reads.
    const auto single = [&](machine::Register value, Opcode opcode,
                            unsigned bits) -> const machine::Instruction* {
        if (!integer(value, bits) || uses[value.id] != 1) return nullptr;
        const auto* found = definitions[value.id];
        return found && found->kind == machine::InstructionKind::Target &&
                found->defs.size() == 1 && !found->patch &&
                decode_opcode(found->opcode) == opcode
            ? found : nullptr;
    };
    const auto amount_of = [&](const machine::Instruction& value,
                               unsigned bits) -> std::optional<unsigned> {
        const auto* amount = value.operands.size() == 2
            ? std::get_if<machine::ImmediateOperand>(&value.operands[1])
            : nullptr;
        if (!amount || value.uses.size() != 1 || amount->high != 0 ||
            amount->value == 0 || amount->value >= bits) {
            return std::nullopt;
        }
        return static_cast<unsigned>(amount->value);
    };
    // The source and mask of an AND with a constant, which a register
    // holds when ANDI cannot encode it; `constant` names that register.
    // A word extended with zeros is such a mask of its doubleword.
    struct Masked {
        machine::Register source;
        std::uint64_t mask{};
        std::optional<machine::Register> constant;
    };
    const auto masked = [&](const machine::Instruction& value,
                            unsigned bits) -> std::optional<Masked> {
        if (value.opcode == Opcode::Zext && bits == 64 && value.uses.size() == 1 &&
            integer(value.uses.front(), 32)) {
            auto source = value.uses.front();
            if (const auto* word = definitions[source.id];
                word && word->kind == machine::InstructionKind::Target && !word->patch &&
                (word->opcode == Opcode::Trunc || word->opcode == Opcode::Reinterpret) &&
                word->uses.size() == 1 && integer(word->uses.front(), 64)) {
                source = word->uses.front();
            }
            return Masked{source, low_mask(32), std::nullopt};
        }
        if (decode_opcode(value.opcode) != Opcode::And) return std::nullopt;
        if (value.uses.size() == 1 && value.operands.size() == 2) {
            const auto* immediate =
                std::get_if<machine::ImmediateOperand>(&value.operands[1]);
            if (!immediate) return std::nullopt;
            return Masked{value.uses[0], immediate->value & low_mask(bits),
                          std::nullopt};
        }
        if (value.uses.size() != 2) return std::nullopt;
        for (unsigned side = 0; side < 2; ++side) {
            const auto constant = value.uses[side];
            if (!integer(constant, bits)) continue;
            const auto* definition = definitions[constant.id];
            if (!definition ||
                decode_opcode(definition->opcode) != Opcode::Constant ||
                definition->operands.size() != 1) {
                continue;
            }
            const auto* immediate = std::get_if<machine::ImmediateOperand>(
                &definition->operands.front());
            if (!immediate || immediate->high != 0) continue;
            return Masked{value.uses[1 - side],
                          immediate->value & low_mask(bits), constant};
        }
        return std::nullopt;
    };
    // The mask that only one reader reads.
    const auto single_mask = [&](machine::Register value, unsigned bits) {
        const auto* found = single(value, Opcode::And, bits);
        if (!found) found = single(value, Opcode::Zext, bits);
        return found ? masked(*found, bits) : std::nullopt;
    };
    const auto field_operands = [](unsigned position, unsigned size) {
        const auto immediate = [](unsigned value) {
            return machine::ImmediateOperand{value, 0, machine::i32, false};
        };
        return std::pair{immediate(position), immediate(size)};
    };
    const auto byte_swap_stage = [&](const machine::Instruction& root, unsigned bits,
                                     unsigned amount, std::uint64_t low)
        -> std::optional<machine::Register> {
        if (root.opcode != Opcode::Or || root.uses.size() != 2) return std::nullopt;
        const auto lane = [&](machine::Register reg, bool left) -> std::optional<machine::Register> {
            const auto shift = left ? Opcode::Shl : Opcode::ShrU;
            const auto input_mask = left ? low : low << amount;
            const auto output_mask = left ? low << amount : low;
            if (const auto* shifted = single(reg, shift, bits);
                shifted && amount_of(*shifted, bits) == amount) {
                if (const auto value = single_mask(shifted->uses.front(), bits);
                    value && value->mask == input_mask) return value->source;
            }
            if (const auto value = single_mask(reg, bits);
                value && value->mask == output_mask) {
                const auto* shifted = single(value->source, shift, bits);
                if (shifted && amount_of(*shifted, bits) == amount) return shifted->uses.front();
            }
            return std::nullopt;
        };
        for (unsigned side = 0; side < 2; ++side) {
            const auto left = lane(root.uses[side], true);
            if (left && left == lane(root.uses[1 - side], false)) return left;
        }
        return std::nullopt;
    };
    const auto release6_combine = [&](machine::Instruction& instruction, unsigned bits) {
        if (!options_.machine_dce || !release6(subtarget_) ||
            (bits == 64 && !subtarget_.has_feature(Feature::Mips64r6)) ||
            instruction.uses.size() != 2) return false;
        const auto replace = [&](Opcode opcode, machine::Register left,
                                 machine::Register right, unsigned field) {
            instruction.opcode = opcode;
            instruction.uses = {left, right};
            instruction.operands = {register_operand(left), register_operand(right),
                                    immediate_operand(field, 0, machine::i32)};
        };
        if (instruction.opcode == Opcode::Add) {
            for (unsigned side = 0; side < 2; ++side) {
                const auto* shift = single(instruction.uses[side], Opcode::Shl, bits);
                const auto amount = shift ? amount_of(*shift, bits) : std::nullopt;
                if (amount && *amount <= 4) {
                    replace(Opcode::ScaledAdd, shift->uses.front(), instruction.uses[1 - side], *amount);
                    return true;
                }
            }
        }
        if (instruction.opcode != Opcode::Or) return false;
        for (unsigned side = 0; side < 2; ++side) {
            const auto* left = single(instruction.uses[side], Opcode::Shl, bits);
            const auto* right = single(instruction.uses[1 - side], Opcode::ShrU, bits);
            const auto shift_count = left ? amount_of(*left, bits) : std::nullopt;
            if (shift_count && *shift_count % 8 == 0 && right && amount_of(*right, bits) == bits - *shift_count) {
                replace(Opcode::AlignBytes, right->uses.front(), left->uses.front(), *shift_count / 8);
                return true;
            }
        }
        const auto mask = low_mask(bits);
        const auto previous_stage = [&](machine::Register value) {
            return integer(value, bits) && uses[value.id] == 2 ? definitions[value.id] : nullptr;
        };
        const auto fourth = byte_swap_stage(instruction, bits, 4, 0x0f0f0f0f0f0f0f0fULL & mask);
        const auto* second = fourth ? previous_stage(*fourth) : nullptr;
        const auto half = second ? byte_swap_stage(*second, bits, 2, 0x3333333333333333ULL & mask) : std::nullopt;
        const auto* first = half ? previous_stage(*half) : nullptr;
        if (const auto input = first ? byte_swap_stage(*first, bits, 1, 0x5555555555555555ULL & mask) :
                                      std::nullopt) {
            instruction.opcode = Opcode::ReverseByteBits;
            instruction.uses = {*input};
            instruction.operands = {register_operand(*input)};
            return true;
        }
        return false;
    };
    // Inserts first, so the masks that clear their fields stay masks.
    std::unordered_map<const machine::Instruction*, machine::Instruction> constants;
    bool changed = false;
    for (const bool inserts : {true, false}) {
        if (split_inserts && !inserts) break;
        for (auto& block : function.blocks) {
            for (auto& instruction : block.instructions) {
                if (instruction.kind != machine::InstructionKind::Target ||
                    instruction.defs.size() != 1 || instruction.patch) {
                    continue;
                }
                const auto result = instruction.defs.front();
                const unsigned bits = result.mode.bits;
                if (!integer(result, bits)) continue;
                const auto opcode = decode_opcode(instruction.opcode);
                if (!inserts && macc && opcode == Opcode::Add &&
                    (bits == 32 || (bits == 64 && subtarget_.has_feature(Feature::Vr41Macc))) &&
                    instruction.uses.size() == 2) {
                    using I = Instruction;
                    const bool wide = bits == 64;
                    const auto acc = wide ? I::Dmacc : I::Macc;
                    const auto mult = wide ? I::Dmult : I::Mult;
                    const auto add = wide ? I::Daddu : I::Addu;
                    if (subtarget_.has_instruction(acc) &&
                        subtarget_.latency(I::Mtlo) + subtarget_.latency(acc) <=
                            subtarget_.latency(mult) + subtarget_.latency(I::Mflo) +
                            subtarget_.latency(add)) {
                        for (unsigned side = 0; side < 2; ++side) {
                            const auto* product = single(instruction.uses[side], Opcode::Mul, bits);
                            if (!product || product->uses.size() != 2) continue;
                            const auto base = instruction.uses[1 - side];
                            instruction.opcode = Opcode::MulAcc;
                            instruction.uses = {product->uses[0], product->uses[1], base};
                            instruction.operands = {register_operand(instruction.uses[0]),
                                                    register_operand(instruction.uses[1]),
                                                    register_operand(base)};
                            changed = true;
                            break;
                        }
                    }
                }
                if (!(bits == 32 ? words : bits == 64 && doublewords) ||
                    instruction.opcode == Opcode::MulAcc) continue;
                if (inserts != (opcode == Opcode::Or)) continue;
                if (release6_combine(instruction, bits)) {
                    changed = true;
                    continue;
                }
                const auto extract = [&](machine::Register source,
                                         unsigned position, unsigned size) {
                    const auto [first, second] = field_operands(position, size);
                    instruction.opcode = Opcode::Extract;
                    instruction.uses = {source};
                    instruction.operands = {machine::RegisterOperand{source},
                                            first, second};
                    changed = true;
                };
                if (octeon && (opcode == Opcode::Shl || opcode == Opcode::ShrS)) {
                    const auto amount = amount_of(instruction, bits);
                    const auto shift = opcode == Opcode::Shl;
                    const auto low = amount && shift
                        ? single_mask(instruction.uses.front(), bits) : std::nullopt;
                    const auto* inner = amount && !shift
                        ? single(instruction.uses.front(), Opcode::Shl, bits) : nullptr;
                    if (low) {
                        if (low->mask != 0 && std::has_single_bit(low->mask + 1)) {
                            const auto size = static_cast<unsigned>(std::popcount(low->mask));
                            using I = Instruction;
                            if (size <= 32 && *amount + size < (bits == 32 ? 32U : 65U) &&
                                favors(subtarget_, *amount >= 32 ? I::Cins32 : I::Cins,
                                       {I::Andi, bits == 32 ? I::Sll : I::Dsll})) {
                                extract(low->source, *amount, size);
                                instruction.opcode = Opcode::ClearInsert;
                                continue;
                            }
                        }
                    } else if (inner) {
                        if (const auto left = amount_of(*inner, bits);
                            left && *amount >= *left && bits - *amount <= 32) {
                            const auto position = *amount - *left;
                            using I = Instruction;
                            if (favors(subtarget_, position >= 32 ? I::Exts32 : I::Exts,
                                       {bits == 32 ? I::Sll : I::Dsll,
                                        bits == 32 ? I::Sra : I::Dsra})) {
                                extract(inner->uses.front(), position, bits - *amount);
                                instruction.opcode = Opcode::SignedExtract;
                                continue;
                            }
                        }
                    }
                }
                if (opcode == Opcode::And || opcode == Opcode::Zext) {
                    const auto mask = masked(instruction, bits);
                    if (octeon && mask && mask->mask == 255) {
                        using I = Instruction;
                        if (const auto* add = single(mask->source, Opcode::Add, bits);
                            add && add->uses.size() == 2 &&
                            favors(subtarget_, I::Baddu,
                                   {bits == 32 ? I::Addu : I::Daddu, I::Andi})) {
                            instruction.opcode = Opcode::ByteAdd;
                            instruction.uses = add->uses;
                            instruction.operands = add->operands;
                            changed = true;
                            continue;
                        }
                    }
                    if (!mask || mask->mask == 0 ||
                        (mask->mask & (mask->mask + 1U)) != 0 ||
                        mask->mask == low_mask(bits)) {
                        continue;
                    }
                    const auto size =
                        static_cast<unsigned>(std::popcount(mask->mask));
                    if (const auto* shift =
                            single(mask->source, Opcode::ShrU, bits)) {
                        if (const auto position = amount_of(*shift, bits)) {
                            extract(shift->uses.front(), *position,
                                    std::min(size, bits - *position));
                            continue;
                        }
                    }
                    // ANDI takes a mask of 16 bits.
                    if (size > 16) extract(mask->source, 0, size);
                    continue;
                }
                if (opcode == Opcode::ShrU) {
                    const auto right = amount_of(instruction, bits);
                    const auto* shift =
                        single(instruction.uses.front(), Opcode::Shl, bits);
                    const auto left = shift ? amount_of(*shift, bits)
                                            : std::nullopt;
                    if (right && left && *right >= *left) {
                        extract(shift->uses.front(), *right - *left,
                                bits - *right);
                    }
                    continue;
                }
                if (opcode != Opcode::Or || instruction.uses.empty() ||
                    instruction.uses.size() > 2) {
                    continue;
                }
                for (unsigned side = 0; side < instruction.uses.size(); ++side) {
                    const auto base_mask = single_mask(instruction.uses[side], bits);
                    if (!base_mask) continue;
                    const auto field = ~base_mask->mask & low_mask(bits);
                    if (field == 0) continue;
                    const auto position = static_cast<unsigned>(std::countr_zero(field));
                    const auto run = field >> position;
                    if ((run & (run + 1U)) != 0) continue;
                    const auto size = static_cast<unsigned>(std::popcount(run));

                    std::optional<std::uint64_t> constant;
                    machine::Register source;
                    if (instruction.uses.size() == 1) {
                        if (instruction.operands.size() != 2) continue;
                        const auto* immediate =
                            std::get_if<machine::ImmediateOperand>(&instruction.operands[1]);
                        if (!immediate || immediate->high != 0) continue;
                        constant = immediate->value & low_mask(bits);
                    } else {
                        source = instruction.uses[1 - side];
                        if (const auto* definition = single(source, Opcode::Constant, bits);
                            definition && definition->operands.size() == 1) {
                            if (const auto* immediate = std::get_if<machine::ImmediateOperand>(
                                    &definition->operands.front());
                                immediate && immediate->high == 0) {
                                constant = immediate->value & low_mask(bits);
                            }
                        }
                    }
                    if (constant) {
                        if (!release2(subtarget_) || release6(subtarget_) ||
                            field == low_mask(bits) || (*constant & ~field) != 0) {
                            continue;
                        }
                        // A full-width clear mask already fits ANDI for a
                        // field at the top of a word. That case saves no
                        // instruction by materializing an INS operand.
                        if (!base_mask->constant) continue;
                        source = create_integer_temporary(function, result.mode,
                                                          instruction.location, "insert.field");
                        auto materialize = target_instruction(Opcode::Constant, instruction.location);
                        materialize.inline_site = instruction.inline_site;
                        materialize.defs = {source};
                        materialize.operands = {immediate_operand(*constant >> position,
                                                                  0, result.mode)};
                        constants.emplace(&instruction, std::move(materialize));
                    } else if (const auto part = single_mask(source, bits);
                               position && part && part->mask == field) {
                        // A field in its place moves down where INS reads it.
                        const auto* shift = single(part->source, Opcode::ShrU, bits);
                        const auto down = shift ? amount_of(*shift, bits).value_or(0) : 0;
                        const bool both = down && down + position < bits;
                        const auto from = both ? shift->uses.front() : part->source;
                        auto& moved = *definitions[source.id];
                        moved.opcode = Opcode::ShrU;
                        moved.uses = {from};
                        moved.operands = {register_operand(from),
                                          immediate_operand(position + (both ? down : 0), 0, machine::i32)};
                    } else {
                        const auto* shifted = single(source, Opcode::Shl, bits);
                        const auto shift_position = shifted ? amount_of(*shifted, bits)
                                                             : std::optional<unsigned>{0};
                        if (shift_position != position) continue;
                        if (shifted) source = shifted->uses.front();
                        // The value must be zero above the field unless
                        // the shift already drops those bits.
                        if (position + size != bits) {
                            const auto low_bits = single_mask(source, bits);
                            if (!low_bits || low_bits->mask != low_mask(size)) continue;
                            source = low_bits->source;
                        }
                    }
                    const auto base = base_mask->source;
                    const auto [first, second] =
                        field_operands(position, size);
                    instruction.opcode = Opcode::Insert;
                    instruction.uses = {base, source};
                    instruction.operands = {machine::RegisterOperand{base},
                                            machine::RegisterOperand{source},
                                            first, second};
                    changed = true;
                    break;
                }
            }
        }
    }
    if (!constants.empty()) {
        for (auto& block : function.blocks) {
            std::vector<machine::Instruction> rebuilt;
            for (auto& instruction : block.instructions) {
                if (auto found = constants.find(&instruction); found != constants.end()) {
                    rebuilt.push_back(std::move(found->second));
                }
                rebuilt.push_back(std::move(instruction));
            }
            block.instructions = std::move(rebuilt);
        }
    }
    return changed;
}

// A 64-bit memory image whose only consumer truncates one word
// needs just those bytes. Keep the access at the original load.
bool MachineLowerer::narrow_word_loads(machine::Function& function) {
    if (!options_.machine_combine || naked_ ||
        !subtarget_.has_feature(Feature::Mips3)) return false;

    struct Reader {
        machine::Instruction* instruction{};
        unsigned count{};
    };
    std::vector<Reader> readers(function.virtual_registers.size());
    const auto note_reader = [&](machine::Instruction& instruction) {
        for (const auto* reads : {&instruction.uses, &instruction.live_across_call}) {
            for (const auto reg : *reads) {
                if (reg.kind != machine::RegisterKind::Virtual) continue;
                auto& reader = readers[reg.id];
                ++reader.count;
                reader.instruction = &instruction;
            }
        }
    };
    for (auto& block : function.blocks)
        for (auto& instruction : block.instructions) note_reader(instruction);

    const auto only_reader = [&](const machine::Instruction& definition)
        -> machine::Instruction* {
        const auto reg = definition.defs.front();
        if (reg.kind != machine::RegisterKind::Virtual ||
            readers[reg.id].count != 1) return nullptr;
        auto* use = readers[reg.id].instruction;
        return use->uses.size() == 1 && use->uses.front() == reg &&
            use->defs.size() == 1 && !use->patch && !use->has_side_effects
            ? use : nullptr;
    };

    std::vector<unsigned> alignment(readers.size());
    for (const auto& value : source_->values) {
        if (value.kind == mir::ValueKind::PointerLoad && value.memory_alignment &&
            value_registers_[value.id.value]) {
            alignment[value_registers_[value.id.value]->value] = value.memory_alignment;
        }
    }
    const auto little = subtarget_.target().data_layout.byte_order == ByteOrder::Little;
    std::unordered_set<const machine::Instruction*> dead;
    const auto narrow = [&](machine::Instruction& load) {
        const auto opcode = decode_opcode(load.opcode);
        const bool unaligned = opcode == Opcode::UnalignedLoadSigned ||
                               opcode == Opcode::UnalignedLoadUnsigned;
        if ((!unaligned && opcode != Opcode::PointerLoadSigned &&
             opcode != Opcode::PointerLoadUnsigned) ||
            load.has_side_effects || load.patch || load.uses.size() != 1 ||
            load.defs.size() != 1 || load.defs.front().mode != machine::i64)
            return;

        auto* truncate = only_reader(load);
        if (!truncate) return;
        machine::Instruction* shift = nullptr;
        if ((truncate->opcode == Opcode::ShrU || truncate->opcode == Opcode::ShrS) &&
            truncate->defs.front().mode == machine::i64 &&
            truncate->operands.size() == 2) {
            const auto* amount =
                std::get_if<machine::ImmediateOperand>(&truncate->operands.back());
            if (!amount || amount->value != 32) return;
            shift = truncate;
            truncate = only_reader(*shift);
        }
        if (!truncate || truncate->opcode != Opcode::Trunc ||
            truncate->defs.front().mode != machine::i32) return;

        const auto* field = load.operands.size() == 2
            ? std::get_if<machine::ImmediateOperand>(&load.operands.back()) : nullptr;
        if (!field && load.operands.size() != 1) return;
        const auto extra = (little == (shift != nullptr)) ? 4U : 0U;
        const auto offset = (field ? static_cast<std::int64_t>(field->value) : 0) + extra;
        const bool merge = unaligned && alignment[load.defs.front().id] < 4;
        if (!std::in_range<std::int16_t>(offset) ||
            !std::in_range<std::int16_t>(offset + (merge ? 3 : 0))) return;

        load.opcode = merge ? Opcode::UnalignedLoadSigned : Opcode::PointerLoadSigned;
        load.defs = truncate->defs;
        if (field) load.operands.pop_back();
        if (offset) load.operands.push_back(immediate_operand(
            static_cast<std::uint64_t>(offset), 0, machine::i32, offset < 0));
        if (!merge) {
            load.may_store = false;
            load.clobbers.clear();
        }
        if (load.memory) {
            load.memory->address.offset += extra;
            load.memory->size = 4;
            if (load.memory->record_offset) *load.memory->record_offset += extra;
        }
        if (shift) dead.insert(shift);
        dead.insert(truncate);
    };
    for (auto& block : function.blocks)
        for (auto& instruction : block.instructions) narrow(instruction);
    if (dead.empty()) return false;
    for (auto& block : function.blocks) {
        std::erase_if(block.instructions, [&](const auto& instruction) {
            return dead.contains(&instruction);
        });
    }
    return true;
}

// Plain doubleword loads and stores can take two word displacements.
// AccessAnalysis withholds memory facts for volatile accesses.
std::optional<std::int64_t> MachineLowerer::second_word_offset(const machine::Instruction& access) {
    if (!access.memory || access.memory->size != 8 ||
        access.memory->address.offset > std::numeric_limits<std::int64_t>::max() - 4)
        return std::nullopt;
    if (access.operands.size() == access.uses.size()) return 4;
    if (access.operands.size() != access.uses.size() + 1) return std::nullopt;
    const auto* field = std::get_if<machine::ImmediateOperand>(&access.operands.back());
    if (!field) return std::nullopt;
    const auto offset = static_cast<std::int64_t>(field->value);
    if (!std::in_range<std::int16_t>(offset) ||
        !std::in_range<std::int16_t>(offset + 4)) return std::nullopt;
    return offset + 4;
}

void MachineLowerer::advance_word(machine::Instruction& access, std::int64_t offset) {
    if (access.operands.size() > access.uses.size()) access.operands.pop_back();
    access.operands.push_back(immediate_operand(
        static_cast<std::uint64_t>(offset), 0, machine::i32, offset < 0));
    access.memory->address.offset += 4;
    if (access.memory->record_offset) *access.memory->record_offset += 4;
}

// Keep the source binding in memory order when a value becomes two
// words. An existing fragment may itself be a field.
void MachineLowerer::describe_word_joins(machine::Function& function,
    const std::unordered_map<std::uint32_t, std::array<machine::Register, 2>>& words) const {
    std::unordered_map<std::uint32_t, std::uint32_t> first;
    const auto& variables = source_->debug_variables;
    for (auto& state : function.debug_states) {
        std::vector<machine::DebugValue> parts;
        std::erase_if(state, [&](const auto& binding) {
            if (!binding.value || binding.value->kind != machine::RegisterKind::Virtual ||
                binding.variable >= variables.size()) return false;
            const auto found = words.find(binding.value->id);
            if (found == words.end()) return false;
            const auto parent = variables[binding.variable].fragment.value_or(
                mir::DebugFragment{{binding.variable}, 0, 8});
            const auto next = static_cast<std::uint32_t>(
                variables.size() + function.debug_fragments.size());
            const auto [it, added] = first.emplace(binding.variable, next);
            for (unsigned i = 0; i < 2; ++i) {
                if (added) function.debug_fragments.push_back(
                    {parent.variable, parent.offset + 4U * i, 4});
                machine::DebugValue part;
                part.variable = it->second + i;
                part.value = found->second[i];
                parts.push_back(part);
            }
            return true;
        });
        if (parts.empty()) continue;
        std::ranges::sort(parts, {}, &machine::DebugValue::variable);
        state.insert(state.end(), parts.begin(), parts.end());
    }
}

// A truncation reads a range of its source's bits: [c, c + w) when it
// truncates a right shift by a constant c. The register that holds that
// range may be a narrower value: the operand of an extension or of a
// constant shift, the side of a bitwise operation whose other side is
// zero there, a constant, or the ABI piece of a parameter that its ABI
// carries in pieces. The truncation then reads that value. A truncation
// of a bitwise operation that only it reads, one side of which is such
// a value or a constant, operates at the narrow width instead.
bool MachineLowerer::narrow_bit_ranges(machine::Function& function) {
    if (!options_.machine_combine || naked_) return false;
    const auto count = function.virtual_registers.size();
    const bool mips3 = subtarget_.has_feature(Feature::Mips3);
    const unsigned register_bits = mips3 ? 64U : 32U;
    std::vector<const machine::Instruction*> definitions(count);
    std::vector<unsigned> uses(count);
    std::vector<std::vector<machine::Instruction*>> readers(count);
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            for (const auto definition : instruction.defs) {
                if (definition.kind == machine::RegisterKind::Virtual &&
                    definition.id < count) {
                    definitions[definition.id] = &instruction;
                }
            }
            for (const auto use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < count) {
                    ++uses[use.id];
                    readers[use.id].push_back(&instruction);
                }
            }
            for (const auto live : instruction.live_across_call) {
                if (live.kind == machine::RegisterKind::Virtual &&
                    live.id < count) {
                    ++uses[live.id];
                }
            }
        }
    }
    const auto integer = [&](machine::Register value) {
        return value.kind == machine::RegisterKind::Virtual &&
            value.id < count && value.mode.bits <= 64 &&
            function.virtual_register_classes[value.id] ==
                machine::VirtualRegisterClass::Integer;
    };
    const auto low_mask = [](unsigned width) {
        return width >= 64 ? ~std::uint64_t{0}
                           : (std::uint64_t{1} << width) - 1U;
    };
    const auto definition_of = [&](machine::Register value)
        -> const machine::Instruction* {
        if (!integer(value)) return nullptr;
        const auto* found = definitions[value.id];
        return found && found->kind == machine::InstructionKind::Target &&
                found->defs.size() == 1 && !found->patch
            ? found : nullptr;
    };
    const auto amount_of = [](const machine::Instruction& value)
        -> std::optional<unsigned> {
        const auto* amount = value.operands.size() == 2
            ? std::get_if<machine::ImmediateOperand>(&value.operands[1])
            : nullptr;
        if (!amount || value.uses.size() != 1 || amount->high != 0 ||
            amount->value >= 64) {
            return std::nullopt;
        }
        return static_cast<unsigned>(amount->value);
    };
    const auto constant_of = [&](machine::Register value)
        -> std::optional<std::uint64_t> {
        const auto* definition = definition_of(value);
        if (!definition || definition->opcode != Opcode::Constant ||
            definition->operands.empty()) {
            return std::nullopt;
        }
        const auto* immediate = std::get_if<machine::ImmediateOperand>(
            &definition->operands.front());
        if (!immediate) return std::nullopt;
        return immediate->value & low_mask(value.mode.bits);
    };
    // The bits of a bitwise operation's immediate right operand.
    const auto right_constant = [](const machine::Instruction& value)
        -> std::optional<std::uint64_t> {
        const auto* immediate = value.operands.size() == 2
            ? std::get_if<machine::ImmediateOperand>(&value.operands[1])
            : nullptr;
        if (!immediate || value.uses.size() != 1) return std::nullopt;
        return immediate->value;
    };

    // Whether bits [offset, offset + width) of `value` are zero.
    std::function<bool(machine::Register, unsigned, unsigned, unsigned)>
        zero;
    zero = [&](machine::Register value, unsigned offset, unsigned width,
               unsigned depth) -> bool {
        if (const auto bits = constant_of(value)) {
            return ((*bits >> offset) & low_mask(width)) == 0;
        }
        const auto* definition = definition_of(value);
        if (!definition || depth > 8) return false;
        if (known_extension(*definition, definitions).zero <= offset) {
            return true;
        }
        const auto bits = value.mode.bits;
        const auto source = definition->uses.empty()
            ? machine::Register{} : definition->uses.front();
        switch (decode_opcode(definition->opcode)) {
        case Opcode::Reinterpret:
            // A widening reinterpretation keeps its source's bits.
            return integer(source) &&
                offset + width <= std::min(source.mode.bits, bits) &&
                zero(source, offset, width, depth + 1);
        case Opcode::Zext:
            if (!integer(source)) return false;
            if (offset >= source.mode.bits) return true;
            return offset + width <= source.mode.bits &&
                zero(source, offset, width, depth + 1);
        case Opcode::Shl:
            if (const auto amount = amount_of(*definition)) {
                if (offset + width <= *amount) return true;
                return offset >= *amount &&
                    zero(source, offset - *amount, width, depth + 1);
            }
            return false;
        case Opcode::ShrU:
            if (const auto amount = amount_of(*definition)) {
                if (offset + *amount >= bits) return true;
                return offset + *amount + width <= bits &&
                    zero(source, offset + *amount, width, depth + 1);
            }
            return false;
        case Opcode::And:
            if (const auto mask = right_constant(*definition)) {
                return ((*mask >> offset) & low_mask(width)) == 0 ||
                    zero(source, offset, width, depth + 1);
            }
            return definition->uses.size() == 2 &&
                (zero(definition->uses[0], offset, width, depth + 1) ||
                 zero(definition->uses[1], offset, width, depth + 1));
        case Opcode::Or:
        case Opcode::Xor:
            if (const auto right = right_constant(*definition)) {
                return ((*right >> offset) & low_mask(width)) == 0 &&
                    zero(source, offset, width, depth + 1);
            }
            return definition->uses.size() == 2 &&
                zero(definition->uses[0], offset, width, depth + 1) &&
                zero(definition->uses[1], offset, width, depth + 1);
        default: return false;
        }
    };

    // Parameters that their ABI carries in pieces, whose whole capture
    // may give way to one capture per piece.
    const auto layout = own_interface_layout(function);
    const auto order = subtarget_.target().data_layout.byte_order;
    const auto pieces_of = [&](const machine::Instruction& value) {
        return layout ? piece_parameter(function, *layout, value)
                      : nullptr;
    };
    std::map<std::pair<std::uint64_t, std::size_t>, machine::Register>
        piece_captures;
    std::vector<machine::Instruction> new_captures;
    std::unordered_set<std::uint32_t> split_captures;

    // Where bits [offset, offset + width) of `value` come from.
    std::function<BitSource(machine::Register, unsigned, unsigned,
                            unsigned)>
        resolve;
    resolve = [&](machine::Register value, unsigned offset,
                  unsigned width, unsigned depth) -> BitSource {
        const BitSource unresolved{std::nullopt, value, offset};
        if (const auto bits = constant_of(value)) {
            return {(*bits >> offset) & low_mask(width), {}, 0};
        }
        const BitSource none{std::uint64_t{0}, {}, 0};
        if (zero(value, offset, width, 0)) return none;
        const auto* definition = definition_of(value);
        if (!definition || depth > 8) return unresolved;
        const auto bits = value.mode.bits;
        const auto source = definition->uses.empty()
            ? machine::Register{} : definition->uses.front();
        switch (decode_opcode(definition->opcode)) {
        case Opcode::Reinterpret:
            if (integer(source) &&
                offset + width <= std::min(source.mode.bits, bits)) {
                return resolve(source, offset, width, depth + 1);
            }
            break;
        case Opcode::Zext:
        case Opcode::Sext:
            if (!integer(source)) break;
            if (offset + width <= source.mode.bits) {
                return resolve(source, offset, width, depth + 1);
            }
            if (definition->opcode == Opcode::Zext &&
                offset >= source.mode.bits) {
                return none;
            }
            if (definition->opcode == Opcode::Sext &&
                offset >= source.mode.bits &&
                source.mode.bits == width) {
                // Copies of the source's sign: a word's own, a narrow
                // source's when its register already holds them above
                // its bits, else the extension's where it fits a
                // register.
                const auto* from = definition_of(source);
                if (width >= 32 ||
                    (from && known_extension(*from, definitions).sign <=
                                 width)) {
                    return {std::nullopt, source, 0, true};
                }
                if (bits <= register_bits) {
                    return {std::nullopt, value, 0, true};
                }
            }
            break;
        case Opcode::Shl:
            if (const auto amount = amount_of(*definition)) {
                if (offset >= *amount) {
                    return resolve(source, offset - *amount, width,
                                   depth + 1);
                }
                if (offset + width <= *amount) return none;
            }
            break;
        case Opcode::ShrU:
        case Opcode::ShrS:
            if (const auto amount = amount_of(*definition);
                amount && offset + *amount + width <= bits) {
                return resolve(source, offset + *amount, width,
                               depth + 1);
            }
            break;
        case Opcode::Or:
        case Opcode::Xor:
            if (const auto right = right_constant(*definition)) {
                if (((*right >> offset) & low_mask(width)) == 0) {
                    return resolve(source, offset, width, depth + 1);
                }
            } else if (definition->uses.size() == 2) {
                if (zero(definition->uses[1], offset, width, 0)) {
                    return resolve(definition->uses[0], offset, width,
                                   depth + 1);
                }
                if (zero(definition->uses[0], offset, width, 0)) {
                    return resolve(definition->uses[1], offset, width,
                                   depth + 1);
                }
            }
            break;
        case Opcode::And:
            if (const auto mask = right_constant(*definition)) {
                const auto kept = (*mask >> offset) & low_mask(width);
                if (kept == low_mask(width)) {
                    return resolve(source, offset, width, depth + 1);
                }
                if (kept == 0) return none;
            } else if (definition->uses.size() == 2) {
                const auto left = definition->uses[0];
                const auto right = definition->uses[1];
                if (zero(left, offset, width, 0) ||
                    zero(right, offset, width, 0)) {
                    return none;
                }
                const auto all = [&](machine::Register bits_set) {
                    const auto bits_of = constant_of(bits_set);
                    return bits_of && ((*bits_of >> offset) &
                                       low_mask(width)) == low_mask(width);
                };
                if (all(right)) {
                    return resolve(left, offset, width, depth + 1);
                }
                if (all(left)) {
                    return resolve(right, offset, width, depth + 1);
                }
            }
            break;
        case Opcode::Parameter: {
            const auto* assignment = options_.cprop_registers
                ? pieces_of(*definition) : nullptr;
            if (!assignment) break;
            const auto index = std::get<machine::ImmediateOperand>(
                definition->operands[0]).value;
            for (std::size_t piece = 0;
                 piece < assignment->pieces.size(); ++piece) {
                const auto& transport = assignment->pieces[piece];
                const auto begin =
                    effective_piece_offset(transport, bits, order);
                if (offset < begin ||
                    offset + width > begin + transport.value_bits) {
                    continue;
                }
                auto& capture = piece_captures[{index, piece}];
                if (capture.mode.bits == 0) {
                    capture = create_integer_temporary(
                        function, {transport.value_bits},
                        definition->location, "parameter.piece");
                    auto added = *definition;
                    added.defs = {capture};
                    added.input_projection = machine::ValueProjection{
                        static_cast<std::uint16_t>(begin),
                        transport.value_bits};
                    new_captures.push_back(std::move(added));
                }
                split_captures.insert(definition->defs.front().id);
                return {std::nullopt, capture, offset - begin};
            }
            break;
        }
        default: break;
        }
        return unresolved;
    };
    const auto exact = [](const BitSource& source, unsigned width) {
        return !source.constant && !source.sign && source.offset == 0 &&
            source.value.mode.bits == width;
    };

    // Rewrites are decided against the unchanged function, keeping use
    // counts current: a value whose last reader goes away releases the
    // values it reads in turn.
    struct Rewrite {
        std::vector<machine::Instruction> before;
        machine::Instruction replacement;
    };
    std::vector<std::unordered_map<std::size_t, Rewrite>> rewrites(
        function.blocks.size());
    std::unordered_map<const machine::Instruction*,
                       std::vector<machine::Register>> current_uses;
    std::unordered_set<const machine::Instruction*> dead;
    std::unordered_set<const machine::Instruction*> arithmetic;
    const auto release = [&](machine::Register value) {
        std::vector<machine::Register> pending{value};
        while (!pending.empty()) {
            const auto released = pending.back();
            pending.pop_back();
            if (!integer(released) || uses[released.id] == 0 ||
                --uses[released.id] != 0) {
                continue;
            }
            const auto* definition = definitions[released.id];
            if (!definition ||
                definition->kind != machine::InstructionKind::Target ||
                definition->defs.size() != 1 || definition->may_load ||
                definition->may_store || definition->has_side_effects ||
                definition->patch ||
                definition->opcode == Opcode::Parameter ||
                definition->opcode == Opcode::Fparameter) {
                continue;
            }
            dead.insert(definition);
            const auto found = current_uses.find(definition);
            const auto& inputs = found != current_uses.end()
                ? found->second : definition->uses;
            pending.insert(pending.end(), inputs.begin(), inputs.end());
        }
    };
    const auto acquire = [&](machine::Register value) {
        if (integer(value)) ++uses[value.id];
    };
    // Instructions that compute a source's bits as a `width`-bit value.
    const auto materialize = [&](const BitSource& source, unsigned width,
                                 const machine::Instruction& like,
                                 std::vector<machine::Instruction>& added)
        -> machine::Register {
        const machine::IntegerMode mode{static_cast<std::uint16_t>(width)};
        const auto make = [&](Opcode opcode, machine::IntegerMode output,
                              std::vector<machine::Operand> operands,
                              std::vector<machine::Register> inputs) {
            const auto result = create_integer_temporary(
                function, output, like.location, "narrow");
            for (const auto input : inputs) acquire(input);
            auto value = target_instruction(opcode, like.location);
            value.inline_site = like.inline_site;
            value.take_debug_place(like);
            value.operands = std::move(operands);
            value.uses = std::move(inputs);
            value.defs = {result};
            added.push_back(std::move(value));
            return result;
        };
        if (source.constant) {
            return make(Opcode::Constant, mode,
                        {immediate_operand(*source.constant, 0, mode)},
                        {});
        }
        if (source.sign) {
            return make(Opcode::ShrS, mode,
                        {register_operand(source.value),
                         immediate_operand(width - 1U, 0, machine::i32)},
                        {source.value});
        }
        if (exact(source, width)) {
            acquire(source.value);
            return source.value;
        }
        auto from = source.value;
        if (source.offset != 0) {
            // The top word of a doubleword shifts arithmetically, so
            // the word is sign-canonical without a truncation.
            const bool sign = mips3 && width == 32 &&
                source.offset + width == from.mode.bits;
            from = make(sign ? Opcode::ShrS : Opcode::ShrU, from.mode,
                        {register_operand(from),
                         immediate_operand(source.offset, 0,
                                           machine::i32)},
                        {from});
        }
        return make(Opcode::Trunc, mode, {register_operand(from)},
                    {from});
    };

    // Whether a bitwise operation that one reader reads computes bits
    // [offset, offset + width) at that width from its operands' bits,
    // one of which is cheap there: a constant, a value of that width,
    // copies of a sign, or such an operation.
    std::function<bool(machine::Register, unsigned, unsigned, unsigned)>
        narrowable;
    narrowable = [&](machine::Register value, unsigned offset,
                     unsigned width, unsigned depth) -> bool {
        if (depth > 4 || !integer(value) ||
            value.mode.bits > register_bits || uses[value.id] != 1) {
            return false;
        }
        const auto* operation = definition_of(value);
        const auto opcode = operation
            ? decode_opcode(operation->opcode) : Opcode::Invalid;
        if (opcode != Opcode::And && opcode != Opcode::Or &&
            opcode != Opcode::Xor) {
            return false;
        }
        const auto cheap = [&](machine::Register side) {
            if (!integer(side)) return false;
            const auto source = resolve(side, offset, width, 0);
            if (source.constant || source.sign || exact(source, width)) {
                return true;
            }
            return source.value == side && source.offset == offset &&
                narrowable(side, offset, width, depth + 1);
        };
        if (operation->uses.size() == 1) {
            return right_constant(*operation).has_value() &&
                cheap(operation->uses[0]);
        }
        return operation->uses.size() == 2 &&
            (cheap(operation->uses[0]) || cheap(operation->uses[1]));
    };
    // A `width`-bit register holding bits [offset, offset + width) of
    // `value`, computed at that width where narrowable() allows.
    std::function<machine::Register(machine::Register, unsigned,
                                    unsigned, const machine::Instruction&,
                                    std::vector<machine::Instruction>&)>
        narrow;
    // This pass runs after immediate selection. A register constant
    // that needed all its bits there may now fit a logical immediate.
    const auto narrow_operands = [&](const machine::Instruction& operation,
                                     unsigned offset, unsigned width,
                                     const machine::Instruction& like,
                                     std::vector<machine::Instruction>& added,
                                     machine::Instruction& result) {
        auto left = operation.uses.front();
        auto literal = right_constant(operation);
        if (literal) {
            *literal = (*literal >> offset) & low_mask(width);
        } else {
            for (const auto side : {1U, 0U}) {
                const auto bits = resolve(operation.uses[side], offset, width, 0);
                if (bits.constant && *bits.constant <= 0xffffU) {
                    literal = bits.constant;
                    left = operation.uses[1U - side];
                    break;
                }
            }
        }
        const auto first = narrow(left, offset, width, like, added);
        result.uses = {first};
        result.operands = {register_operand(first)};
        if (literal) {
            result.operands.push_back(immediate_operand(*literal, 0, first.mode));
        } else {
            const auto second = narrow(operation.uses[1], offset, width, like, added);
            result.uses.push_back(second);
            result.operands.push_back(register_operand(second));
        }
    };
    narrow = [&](machine::Register value, unsigned offset, unsigned width,
                 const machine::Instruction& like,
                 std::vector<machine::Instruction>& added)
        -> machine::Register {
        const auto source = resolve(value, offset, width, 0);
        if (source.constant || source.sign || source.value != value ||
            source.offset != offset ||
            !narrowable(value, offset, width, 0)) {
            return materialize(source, width, like, added);
        }
        const auto& operation = *definition_of(value);
        const machine::IntegerMode mode{static_cast<std::uint16_t>(width)};
        auto computed = target_instruction(operation.opcode, like.location);
        narrow_operands(operation, offset, width, like, added, computed);
        const auto result = create_integer_temporary(
            function, mode, like.location, "narrow");
        computed.inline_site = like.inline_site;
        computed.take_debug_place(like);
        computed.defs = {result};
        added.push_back(std::move(computed));
        return result;
    };

    // The low bits of `value` that its readers use: a mask or a
    // truncation reads fewer than all.
    const auto demanded_bits = [&](machine::Register value) {
        unsigned demanded = 0;
        for (const auto* reader : readers[value.id]) {
            if (dead.contains(reader)) continue;
            if (const auto rewritten = current_uses.find(reader);
                rewritten != current_uses.end() &&
                std::find(rewritten->second.begin(),
                          rewritten->second.end(),
                          value) == rewritten->second.end()) {
                continue;
            }
            unsigned bits = value.mode.bits;
            if (reader->kind == machine::InstructionKind::Target &&
                reader->uses.size() == 1 && reader->uses.front() == value &&
                reader->defs.size() == 1) {
                if (reader->opcode == Opcode::And) {
                    if (const auto mask = right_constant(*reader)) {
                        bits = static_cast<unsigned>(std::bit_width(
                            *mask & low_mask(value.mode.bits)));
                    }
                } else if (reader->opcode == Opcode::Trunc) {
                    bits = std::min(bits,
                                    unsigned{reader->defs.front()
                                                 .mode.bits});
                }
            }
            demanded = std::max(demanded, bits);
        }
        return demanded;
    };

    // The high bits of a narrow load matter to an extension but not
    // to a zero test. A full low mask after a sign extension also asks
    // for zero extension. Let the load supply it for all readers.
    bool changed = false;
    std::vector<bool> masked(count);
    for (auto& block : function.blocks) {
        for (auto& load : block.instructions) {
            if (!load.may_load || load.patch || load.defs.size() != 1) continue;
            const auto source = load.defs.front();
            if (!integer(source) || (source.mode.bits != 8 && source.mode.bits != 16) ||
                uses[source.id] != readers[source.id].size()) continue;
            Opcode replacement;
            switch (decode_opcode(load.opcode)) {
            case Opcode::LoadSigned: replacement = Opcode::LoadUnsigned; break;
            case Opcode::PointerLoadSigned: replacement = Opcode::PointerLoadUnsigned; break;
            case Opcode::IndexedLoadSigned: replacement = Opcode::IndexedLoadUnsigned; break;
            case Opcode::GlobalLoadSigned: replacement = Opcode::GlobalLoadUnsigned; break;
            default: continue;
            }
            bool needed = false;
            const auto accepts = [&](const machine::Instruction* use) {
                if (use->patch || use->kind != machine::InstructionKind::Target) return false;
                if (use->opcode == Opcode::CmpEq || use->opcode == Opcode::CmpNe)
                    return right_constant(*use) == 0;
                if (use->opcode == Opcode::Sext && use->defs.size() == 1 && integer(use->defs.front())) {
                    const auto id = use->defs.front().id;
                    if (uses[id] != 1 || readers[id].empty()) return false;
                    const auto& mask = *readers[id].front();
                    if (mask.patch || mask.opcode != Opcode::And ||
                        right_constant(mask) != low_mask(source.mode.bits)) return false;
                } else if (use->opcode != Opcode::Zext) return false;
                needed = true;
                return true;
            };
            if (!std::ranges::all_of(readers[source.id], accepts) || !needed) continue;
            load.opcode = replacement;
            for (auto* use : readers[source.id]) {
                if (use->opcode != Opcode::Sext) continue;
                masked[use->defs.front().id] = true;
                use->opcode = Opcode::Zext;
            }
            changed = true;
        }
    }
    if (changed) native::discard_debug_values(function, masked);

    // An ordinary load or a join used only by the two word projections
    // can produce the words directly. The ABI pieces are visible here,
    // after boundary lowering.
    std::unordered_map<std::size_t, std::vector<machine::Instruction>> at_exit;
    std::unordered_map<std::uint32_t, std::array<machine::Register, 2>> split;
    if (mips3) {
        const auto pure = [&](const machine::Instruction& op, machine::Register from) {
            return op.defs.size() == 1 && integer(op.defs.front()) &&
                op.uses.size() == 1 && op.uses.front() == from && !op.patch &&
                !op.has_side_effects && !op.may_load && !op.may_store;
        };
        for (auto& block : function.blocks) {
            for (std::size_t index = 0; index < block.instructions.size(); ++index) {
                auto& producer = block.instructions[index];
                const bool load = options_.optimize_for == OptimizationGoal::Speed &&
                    (producer.opcode == Opcode::PointerLoadSigned ||
                     producer.opcode == Opcode::PointerLoadUnsigned) && producer.uses.size() == 1;
                if ((!load && !phi_instruction(producer)) || producer.defs.size() != 1 ||
                    producer.patch || producer.has_side_effects) continue;
                const auto whole = producer.defs.front();
                if (!integer(whole) || whole.mode != machine::i64 ||
                    uses[whole.id] != 2 || readers[whole.id].size() != 2) continue;
                auto* lo = readers[whole.id][0];
                auto* shift = readers[whole.id][1];
                if (shift->opcode == Opcode::Trunc) std::swap(lo, shift);
                if (!pure(*lo, whole) || lo->opcode != Opcode::Trunc ||
                    lo->defs.front().mode != machine::i32 || !pure(*shift, whole) ||
                    (shift->opcode != Opcode::ShrU && shift->opcode != Opcode::ShrS) ||
                    amount_of(*shift) != 32) continue;
                const auto upper = shift->defs.front();
                if (upper.mode != machine::i64 || uses[upper.id] != 1 ||
                    readers[upper.id].size() != 1) continue;
                auto* hi = readers[upper.id].front();
                if (!pure(*hi, upper) || hi->opcode != Opcode::Trunc ||
                    hi->defs.front().mode != machine::i32) continue;

                if (load) {
                    // Avoid an extra memory read when both words go
                    // straight to the outgoing argument area. Keep the
                    // wide load available for forwarding to the stack.
                    const auto stacked = [&](machine::Register word) {
                        const auto& users = readers[word.id];
                        return users.size() == 1 && users.front()->opcode == Opcode::OutgoingStore;
                    };
                    if (stacked(lo->defs.front()) && stacked(hi->defs.front())) continue;
                    // Each word load supplies a sign-canonical word.
                    // Keep both reads at the original access, before
                    // any intervening store or call.
                    const auto offset = second_word_offset(producer);
                    if (!offset) continue;
                    std::array words{lo->defs.front(), hi->defs.front()};
                    if (order == ByteOrder::Big) std::swap(words[0], words[1]);
                    if (!function.debug_states.empty()) split[whole.id] = words;
                    auto& rewrite = rewrites[block.id.value][index];
                    auto word = producer;
                    word.opcode = Opcode::PointerLoadSigned;
                    word.memory->size = 4;
                    word.defs = {words[0]};
                    word.debug_definition = machine::VirtualRegisterId{words[0].id};
                    rewrite.before.push_back(word);
                    word.defs = {words[1]};
                    word.debug_definition = machine::VirtualRegisterId{words[1].id};
                    advance_word(word, *offset);
                    rewrite.replacement = std::move(word);
                    acquire(producer.uses.front());
                    for (auto r : {whole, upper, words[0], words[1]}) definitions[r.id] = nullptr;
                    dead.insert(lo);
                    dead.insert(shift);
                    dead.insert(hi);
                    changed = true;
                    continue;
                }

                // An incoming pair saves the pack. Charge a split
                // for an input still in a doubleword register.
                unsigned pairs = 0, other = 0;
                for (const auto value : producer.uses) {
                    if (!integer(value) || value.mode != machine::i64 ||
                        !definitions[value.id]) { pairs = 0; break; }
                    if (constant_of(value) ||
                        definitions[value.id]->kind == machine::InstructionKind::ImplicitDef) continue;
                    if (exact(resolve(value, 0, 32, 0), 32) &&
                        exact(resolve(value, 32, 32, 0), 32)) ++pairs;
                    else ++other;
                }
                if (pairs <= other) continue;
                auto low = producer;
                auto high = producer;
                low.defs = lo->defs;
                high.defs = hi->defs;
                low.uses.clear();
                high.uses.clear();
                for (std::size_t k = 0; k < producer.operands.size(); k += 2) {
                    const auto from = std::get<machine::BlockOperand>(producer.operands[k]).target;
                    const auto value = std::get<machine::RegisterOperand>(producer.operands[k + 1]).value;
                    auto& added = at_exit[from.value];
                    const auto word = [&](machine::Instruction& phi, unsigned start) {
                        machine::Register part;
                        if (definitions[value.id]->kind == machine::InstructionKind::ImplicitDef) {
                            part = create_integer_temporary(function, machine::i32, producer.location, "word");
                            added.push_back(machine::implicit_def(part, producer.location));
                        } else {
                            part = materialize(resolve(value, start, 32, 0), 32,
                                               producer, added);
                        }
                        phi.operands[k + 1] = register_operand(part);
                        phi.uses.push_back(part);
                    };
                    word(low, 0);
                    word(high, 32);
                }
                for (const auto value : producer.uses) release(value);
                if (!function.debug_states.empty()) {
                    const auto describe = [&](machine::Register value, machine::Register lower,
                                              machine::Register upper_word) {
                        auto& parts = split[value.id];
                        parts = {lower, upper_word};
                        if (order == ByteOrder::Big) std::swap(parts[0], parts[1]);
                    };
                    // Releasing an incoming pack can end a binding
                    // before the join, e.g. across an intervening call.
                    // Only name words already available on that path.
                    for (std::size_t k = 0; k < producer.operands.size(); k += 2) {
                        const auto value = std::get<machine::RegisterOperand>(producer.operands[k + 1]).value;
                        const auto input = k / 2;
                        if (dead.contains(definitions[value.id]) &&
                            low.uses[input].id < count && high.uses[input].id < count)
                            describe(value, low.uses[input], high.uses[input]);
                    }
                    // Argument placement can consume the last virtual
                    // use without emitting a move. The incoming copies
                    // still establish both words at the join.
                    low.debug_definition = machine::VirtualRegisterId{low.defs.front().id};
                    high.debug_definition = machine::VirtualRegisterId{high.defs.front().id};
                    describe(whole, low.defs.front(), high.defs.front());
                }
                // The word definitions are now PHIs, so neither
                // projection may participate in further rewrites.
                definitions[lo->defs.front().id] = nullptr;
                definitions[hi->defs.front().id] = nullptr;
                definitions[whole.id] = nullptr;
                dead.insert(lo);
                dead.insert(shift);
                dead.insert(hi);
                auto& rewrite = rewrites[block.id.value][index];
                rewrite.before.push_back(std::move(low));
                rewrite.replacement = std::move(high);
                changed = true;
            }
        }
    }
    // A rewrite may leave a truncation the only reader of a value,
    // so truncations are visited again until nothing changes.
    for (bool progress = true; progress;) {
        progress = false;
        for (std::size_t block = 0; block < function.blocks.size();
             ++block) {
            const auto& instructions = function.blocks[block].instructions;
            for (std::size_t index = 0; index < instructions.size();
                 ++index) {
                const auto& instruction = instructions[index];
                if (instruction.kind != machine::InstructionKind::Target ||
                    instruction.opcode != Opcode::Trunc ||
                    instruction.uses.size() != 1 ||
                    instruction.defs.size() != 1 || instruction.patch ||
                    !integer(instruction.uses.front()) ||
                    !integer(instruction.defs.front()) ||
                    dead.contains(&instruction) ||
                    rewrites[block].contains(index)) {
                    continue;
                }
                const auto width = instruction.defs.front().mode.bits;
                const auto truncated = instruction.uses.front();
                auto read = truncated;
                unsigned offset = 0;
                // A truncated right shift reads its operand's bits from the
                // shift amount up.
                const auto* shift = definition_of(read);
                if (shift && (shift->opcode == Opcode::ShrU ||
                              shift->opcode == Opcode::ShrS)) {
                    const auto amount = amount_of(*shift);
                    if (amount && *amount + width <= read.mode.bits &&
                        integer(shift->uses.front())) {
                        read = shift->uses.front();
                        offset = *amount;
                    } else {
                        shift = nullptr;
                    }
                } else {
                    shift = nullptr;
                }
                // The shift goes away with this truncation when only it
                // reads the shift.
                const bool own_shift = shift && uses[truncated.id] == 1;
                const auto found = resolve(read, offset, width, 0);
                Rewrite rewrite;
                rewrite.replacement = instruction;
                auto& replacement = rewrite.replacement;
                if (!found.constant && found.value == read &&
                    found.offset == offset) {
                    // Nothing narrower holds the bits. A bitwise operation
                    // that only this truncation reads may operate at the
                    // narrow width instead.
                    if ((!shift || own_shift) &&
                        narrowable(read, offset, width, 0)) {
                        const auto& operation = *definition_of(read);
                        replacement.opcode = operation.opcode;
                        narrow_operands(operation, offset, width, instruction,
                                        rewrite.before, replacement);
                        current_uses[&instruction] = replacement.uses;
                        release(truncated);
                        rewrites[block].emplace(index, std::move(rewrite));
                        changed = true;
                        progress = true;
                        continue;
                    }
                    // Readers that use only the low bits may take them
                    // from a register that holds just those.
                    const auto demanded =
                        demanded_bits(instruction.defs.front());
                    const auto partial = demanded != 0 &&
                            demanded < width
                        ? resolve(read, offset, demanded, 0)
                        : found;
                    if (!partial.sign &&
                        (partial.constant ||
                         ((partial.value != read ||
                           partial.offset != offset) &&
                          partial.value.mode.bits >= width &&
                          partial.value.mode.bits <= register_bits &&
                          (partial.offset == 0 || own_shift ||
                           partial.value.mode.bits == width)))) {
                        if (partial.constant) {
                            replacement.opcode = Opcode::Constant;
                            replacement.operands = {immediate_operand(
                                *partial.constant, 0,
                                instruction.defs.front().mode)};
                            replacement.uses.clear();
                        } else {
                            auto from = partial.value;
                            acquire(from);
                            if (partial.offset != 0 &&
                                from.mode.bits == width) {
                                replacement.opcode = Opcode::ShrU;
                                replacement.operands = {
                                    register_operand(from),
                                    immediate_operand(partial.offset, 0,
                                                      machine::i32)};
                                replacement.uses = {from};
                            } else {
                                if (partial.offset != 0) {
                                    const auto shifted =
                                        create_integer_temporary(
                                            function, from.mode,
                                            instruction.location,
                                            "narrow");
                                    auto value = target_instruction(
                                        Opcode::ShrU,
                                        instruction.location);
                                    value.inline_site =
                                        instruction.inline_site;
                                    value.operands = {
                                        register_operand(from),
                                        immediate_operand(
                                            partial.offset, 0,
                                            machine::i32)};
                                    value.uses = {from};
                                    value.defs = {shifted};
                                    rewrite.before.push_back(
                                        std::move(value));
                                    from = shifted;
                                }
                                replacement.opcode =
                                    from.mode.bits == width
                                    ? Opcode::Reinterpret
                                    : Opcode::Trunc;
                                replacement.operands = {
                                    register_operand(from)};
                                replacement.uses = {from};
                            }
                        }
                        current_uses[&instruction] = replacement.uses;
                        release(truncated);
                        rewrites[block].emplace(index,
                                                std::move(rewrite));
                        changed = true;
                        progress = true;
                        continue;
                    }
                    if (mips3 && width == 32 && own_shift &&
                        offset + width == read.mode.bits &&
                        shift->opcode == Opcode::ShrU) {
                        arithmetic.insert(shift);
                        changed = true;
                    }
                    continue;
                }
                const bool narrow_source = found.constant.has_value() ||
                    found.sign || exact(found, width);
                // A range of another register costs a shift unless this
                // replaces one, and pairs take no new shifts.
                if (!narrow_source &&
                    ((found.offset != 0 && !own_shift) ||
                     found.value.mode.bits > register_bits)) {
                    continue;
                }
                if (found.constant) {
                    replacement.opcode = Opcode::Constant;
                    replacement.operands = {immediate_operand(
                        *found.constant, 0, instruction.defs.front().mode)};
                    replacement.uses.clear();
                } else if (found.sign) {
                    acquire(found.value);
                    replacement.opcode = Opcode::ShrS;
                    replacement.operands = {
                        register_operand(found.value),
                        immediate_operand(width - 1U, 0, machine::i32)};
                    replacement.uses = {found.value};
                } else if (exact(found, width)) {
                    acquire(found.value);
                    replacement.opcode = Opcode::Reinterpret;
                    replacement.operands = {register_operand(found.value)};
                    replacement.uses = {found.value};
                } else {
                    auto from = found.value;
                    acquire(from);
                    if (found.offset != 0) {
                        const auto shifted = create_integer_temporary(
                            function, from.mode, instruction.location,
                            "narrow");
                        const bool sign = mips3 && width == 32 &&
                            found.offset + width == from.mode.bits;
                        auto value = target_instruction(
                            sign ? Opcode::ShrS : Opcode::ShrU,
                            instruction.location);
                        value.inline_site = instruction.inline_site;
                        value.operands = {
                            register_operand(from),
                            immediate_operand(found.offset, 0,
                                              machine::i32)};
                        value.uses = {from};
                        value.defs = {shifted};
                        rewrite.before.push_back(std::move(value));
                        from = shifted;
                    }
                    replacement.operands = {register_operand(from)};
                    replacement.uses = {from};
                }
                current_uses[&instruction] = replacement.uses;
                release(truncated);
                rewrites[block].emplace(index, std::move(rewrite));
                changed = true;
                progress = true;
            }
        }
    }

    // Both words may already be available, for example after an
    // o32 call. If only a store reads the pack, one more store saves
    // the shifts and OR. Recheck uses after folding word projections.
    if (mips3 && options_.optimize_for == OptimizationGoal::Speed) {
        for (const auto& block : function.blocks) {
            for (std::size_t index = 0; index < block.instructions.size(); ++index) {
                const auto& store = block.instructions[index];
                if (store.opcode != Opcode::PointerStore || store.patch || store.uses.size() != 2) continue;
                const auto offset = second_word_offset(store);
                if (!offset) continue;
                const auto packed = store.uses[1];
                if (!integer(packed) || packed.mode != machine::i64 ||
                    uses[packed.id] != 1 || !definition_of(packed)) continue;
                const auto low = resolve(packed, 0, 32, 0);
                const auto high = resolve(packed, 32, 32, 0);
                if (!exact(low, 32) || (!exact(high, 32) &&
                    (high.constant != 0 || selects_bit_fields(subtarget_, 64)))) continue;
                auto& rewrite = rewrites[block.id.value][index];
                const auto lo = materialize(low, 32, store, rewrite.before);
                const auto hi = materialize(high, 32, store, rewrite.before);
                std::array parts{lo, hi};
                if (order == ByteOrder::Big) std::swap(parts[0], parts[1]);
                if (!function.debug_states.empty()) split[packed.id] = parts;
                auto word = store;
                word.memory->size = 4;
                word.uses[1] = parts[0];
                word.operands[1] = register_operand(parts[0]);
                rewrite.before.push_back(word);
                word.uses[1] = parts[1];
                word.operands[1] = register_operand(parts[1]);
                advance_word(word, *offset);
                rewrite.replacement = std::move(word);
                release(packed);
                changed = true;
            }
        }
    }
    if (!split.empty()) describe_word_joins(function, split);
    if (!changed) return false;

    // Resolution may have named piece captures that no rewrite kept.
    std::unordered_set<std::uint32_t> read_captures;
    const auto note_reads = [&](const machine::Instruction& value) {
        for (const auto use : value.uses) {
            if (use.kind == machine::RegisterKind::Virtual &&
                use.id >= count) {
                read_captures.insert(use.id);
            }
        }
    };
    for (std::size_t block = 0; block < function.blocks.size(); ++block) {
        if (auto added = at_exit.find(block); added != at_exit.end())
            for (const auto& word : added->second) note_reads(word);
        for (const auto& [index, rewrite] : rewrites[block]) {
            if (dead.contains(
                    &function.blocks[block].instructions[index])) {
                continue;
            }
            for (const auto& value : rewrite.before) note_reads(value);
            note_reads(rewrite.replacement);
        }
    }

    for (std::size_t block = 0; block < function.blocks.size(); ++block) {
        auto& instructions = function.blocks[block].instructions;
        std::vector<machine::Instruction> rebuilt;
        rebuilt.reserve(instructions.size());
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            auto& instruction = instructions[index];
            if (dead.contains(&instruction)) continue;
            if (arithmetic.contains(&instruction)) {
                instruction.opcode = Opcode::ShrS;
            }
            const bool whole = instruction.opcode == Opcode::Parameter &&
                !instruction.input_projection &&
                instruction.defs.size() == 1 &&
                split_captures.contains(instruction.defs.front().id);
            if (whole) {
                // The piece captures that something reads join the
                // whole capture, which goes away once nothing reads it.
                for (auto& capture : new_captures) {
                    if (capture.operands == instruction.operands &&
                        read_captures.contains(
                            capture.defs.front().id)) {
                        rebuilt.push_back(std::move(capture));
                    }
                }
                if (uses[instruction.defs.front().id] == 0) continue;
            }
            const auto found = rewrites[block].find(index);
            if (found == rewrites[block].end()) {
                rebuilt.push_back(std::move(instruction));
                continue;
            }
            for (auto& value : found->second.before) {
                rebuilt.push_back(std::move(value));
            }
            rebuilt.push_back(std::move(found->second.replacement));
        }
        if (auto added = at_exit.find(block); added != at_exit.end()) {
            auto& words = added->second;
            rebuilt.insert(rebuilt.end() - 1, std::make_move_iterator(words.begin()),
                           std::make_move_iterator(words.end()));
        }
        instructions = std::move(rebuilt);
    }
    // A PHI's copy of a parameter's capture remains, so that a loop
    // value starting from a parameter is not drawn into the parameter's
    // ABI register; other copies go away.
    if (options_.cprop_registers) {
        std::unordered_set<std::uint32_t> captures;
        std::unordered_set<std::uint32_t> phi_inputs;
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                if (instruction.opcode == Opcode::Parameter &&
                    instruction.defs.size() == 1) {
                    captures.insert(instruction.defs.front().id);
                }
                if (instruction.opcode == Opcode::Phi) {
                    for (const auto use : instruction.uses) {
                        phi_inputs.insert(use.id);
                    }
                }
            }
        }
        (void)native::propagate_virtual_register_copies(
            function, [&](const machine::Instruction& value) {
                return value.opcode == Opcode::Reinterpret &&
                    value.uses.size() == 1 && value.defs.size() == 1 &&
                    !(captures.contains(value.uses.front().id) &&
                      phi_inputs.contains(value.defs.front().id));
            });
    }
    return true;
}

} // namespace detail

} // namespace cross::mips
