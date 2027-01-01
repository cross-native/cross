// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/register_allocation.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/vector_forms.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

void MachineLowerer::propagate_machine_copies() {
    if (!options_.cprop_registers && !hir_.function(current_.source).naked) return;
    const auto is_copy = [](const machine::Instruction& instruction) {
        if (instruction.opcode == Opcode::Expect ||
            instruction.opcode == Opcode::Reinterpret ||
            instruction.opcode == Opcode::Freinterpret) {
            return true;
        }
        if (instruction.opcode != Opcode::Vcast) return false;
        std::vector<const machine::ImmediateOperand*> shapes;
        for (const auto& operand : instruction.operands) {
            if (const auto* shape =
                    std::get_if<machine::ImmediateOperand>(&operand)) {
                shapes.push_back(shape);
            }
        }
        return shapes.size() == 2 &&
               shapes[0]->value == shapes[1]->value &&
               shapes[0]->high == shapes[1]->high &&
               shapes[0]->is_signed == shapes[1]->is_signed;
    };
    (void)native::propagate_virtual_register_copies(current_, is_copy);
}

void MachineLowerer::fold_splat_constants() {
    if (!options_.machine_combine) return;
    const auto count = current_.virtual_registers.size();
    std::vector<std::optional<machine::ImmediateOperand>> constants(count);
    std::vector<unsigned> uses(count);
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < count) {
                    ++uses[use.id];
                }
            }
            if ((instruction.opcode != Opcode::Constant &&
                 instruction.opcode != Opcode::Fconstant) ||
                instruction.defs.size() != 1 ||
                instruction.defs.front().kind !=
                    machine::RegisterKind::Virtual ||
                instruction.operands.empty()) {
                continue;
            }
            if (const auto* immediate =
                    std::get_if<machine::ImmediateOperand>(
                        &instruction.operands.front())) {
                constants[instruction.defs.front().id] = *immediate;
            }
        }
    }
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.opcode != Opcode::Vsplat ||
                instruction.uses.size() != 1 ||
                instruction.uses.front().kind !=
                    machine::RegisterKind::Virtual ||
                instruction.operands.size() < 2) {
                continue;
            }
            // A literal with other uses stays for them; the splat still
            // takes the immediate, which later combines can fold.
            const auto source = instruction.uses.front();
            if (source.id >= constants.size() || !constants[source.id]) {
                continue;
            }
            instruction.opcode = Opcode::VsplatConstant;
            instruction.operands.front() = *constants[source.id];
            instruction.uses.clear();
            if (uses[source.id] != 0) --uses[source.id];
        }
    }
    for (auto& block : current_.blocks) {
        std::erase_if(
            block.instructions,
            [&](const machine::Instruction& instruction) {
                if ((instruction.opcode != Opcode::Constant &&
                     instruction.opcode != Opcode::Fconstant) ||
                    instruction.defs.size() != 1 ||
                    instruction.defs.front().kind !=
                        machine::RegisterKind::Virtual) {
                    return false;
                }
                const auto id = instruction.defs.front().id;
                return id < uses.size() && uses[id] == 0;
            });
    }
}

void MachineLowerer::fold_vector_qword_multiply_immediates() {
    // Without a packed qword multiply the lanes are multiplied one by
    // one from both operands.
    if (!options_.machine_combine ||
        !packed_integer_operation_supported(subtarget_, Opcode::VmulImm,
                                            64, 128, false)) {
        return;
    }
    std::vector<const machine::Instruction*> definitions(
        current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.defs.size() == 1 &&
                instruction.defs.front().kind ==
                    machine::RegisterKind::Virtual &&
                instruction.defs.front().id < definitions.size()) {
                definitions[instruction.defs.front().id] = &instruction;
            }
        }
    }
    const auto splat_constant = [&](machine::Register value)
        -> std::optional<std::uint64_t> {
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= definitions.size()) {
            return std::nullopt;
        }
        const auto* definition = definitions[value.id];
        if (!definition) {
            return std::nullopt;
        }
        const machine::ImmediateOperand* immediate = nullptr;
        if (definition->opcode == Opcode::VsplatConstant &&
            !definition->operands.empty()) {
            immediate = std::get_if<machine::ImmediateOperand>(
                &definition->operands.front());
        } else if (definition->opcode == Opcode::Vsplat &&
                   definition->uses.size() == 1) {
            const auto scalar = definition->uses.front();
            const auto* scalar_definition =
                scalar.kind == machine::RegisterKind::Virtual &&
                        scalar.id < definitions.size()
                    ? definitions[scalar.id]
                    : nullptr;
            if (scalar_definition &&
                scalar_definition->opcode == Opcode::Constant &&
                !scalar_definition->operands.empty()) {
                immediate = std::get_if<machine::ImmediateOperand>(
                    &scalar_definition->operands.front());
            }
        }
        if (!immediate || immediate->high != 0) return std::nullopt;
        return immediate->value;
    };
    const auto simple_scale = [](std::uint64_t constant) {
        return constant == 0 || constant == 1 ||
               std::has_single_bit(constant) ||
               (constant > 1 &&
                std::has_single_bit(constant - 1U)) ||
               (constant != std::numeric_limits<std::uint64_t>::max() &&
                std::has_single_bit(constant + 1U));
    };
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.opcode != Opcode::Vmul ||
                instruction.uses.size() != 2 ||
                instruction.operands.empty()) {
                continue;
            }
            const auto* shape =
                std::get_if<machine::ImmediateOperand>(
                    &instruction.operands.back());
            if (!shape || shape->value != 64 ||
                (shape->high & (1ULL << 32U)) != 0) {
                continue;
            }
            std::optional<std::uint64_t> scale;
            machine::Register source{};
            if (const auto right =
                    splat_constant(instruction.uses[1])) {
                scale = right;
                source = instruction.uses[0];
            } else if (const auto left =
                           splat_constant(instruction.uses[0])) {
                scale = left;
                source = instruction.uses[1];
            }
            if (!scale || !simple_scale(*scale)) continue;
            const auto metadata = instruction.operands.back();
            instruction.opcode = Opcode::VmulImm;
            instruction.uses = {source};
            instruction.operands = {
                register_operand(source),
                immediate_operand(*scale, 0, machine::i64),
                metadata};
        }
    }
}

void MachineLowerer::hoist_vector_qword_multiply_high_halves() {
    if (!options_.vector_combine || !options_.expensive_optimizations ||
        options_.optimize_for != OptimizationGoal::Speed ||
        !subtarget_.has_feature(Feature::Avx2) ||
        subtarget_.has_feature(Feature::Avx512dq) ||
        current_.entry.value >= current_.blocks.size()) {
        return;
    }
    std::vector<const machine::Instruction*> definitions(
        current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.defs.size() == 1 &&
                instruction.defs.front().kind ==
                    machine::RegisterKind::Virtual &&
                instruction.defs.front().id < definitions.size()) {
                definitions[instruction.defs.front().id] = &instruction;
            }
        }
    }
    const auto splat_constant = [&](machine::Register value)
        -> std::optional<std::uint64_t> {
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= definitions.size()) {
            return std::nullopt;
        }
        const auto* definition = definitions[value.id];
        if (!definition) return std::nullopt;
        const machine::ImmediateOperand* immediate{};
        if (definition->opcode == Opcode::VsplatConstant &&
            !definition->operands.empty()) {
            immediate = std::get_if<machine::ImmediateOperand>(
                &definition->operands.front());
        } else if (definition->opcode == Opcode::Vsplat &&
                   definition->uses.size() == 1) {
            const auto scalar = definition->uses.front();
            const auto* scalar_definition =
                scalar.kind == machine::RegisterKind::Virtual &&
                        scalar.id < definitions.size()
                    ? definitions[scalar.id]
                    : nullptr;
            if (scalar_definition &&
                scalar_definition->opcode == Opcode::Constant &&
                !scalar_definition->operands.empty()) {
                immediate = std::get_if<machine::ImmediateOperand>(
                    &scalar_definition->operands.front());
            }
        }
        if (!immediate || immediate->high != 0) return std::nullopt;
        return immediate->value;
    };

    std::unordered_map<std::uint32_t, unsigned> counts;
    std::unordered_map<std::uint32_t, std::uint64_t> high_halves;
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode != Opcode::Vmul ||
                instruction.uses.size() != 2 ||
                instruction.operands.empty()) {
                continue;
            }
            const auto* shape =
                std::get_if<machine::ImmediateOperand>(
                    &instruction.operands.back());
            if (!shape || shape->value != 64 ||
                (shape->high & (1ULL << 32U)) != 0) {
                continue;
            }
            for (const auto use : instruction.uses) {
                const auto constant = splat_constant(use);
                if (!constant || (*constant >> 32U) == 0) continue;
                ++counts[use.id];
                high_halves[use.id] = *constant >> 32U;
                break;
            }
        }
    }

    if (counts.empty()) return;
    const auto position = insertion_points().entry;
    if (!position) return;
    std::unordered_map<std::uint32_t, machine::Register> cached_high;
    std::vector<machine::Instruction> materializers;
    for (const auto& [constant_id, count] : counts) {
        if (count < 2 || constant_id >= definitions.size() ||
            !definitions[constant_id]) {
            continue;
        }
        const auto* definition = definitions[constant_id];
        if (definition->operands.empty()) continue;
        const auto mode = current_.virtual_registers[constant_id];
        const machine::VirtualRegisterId id{
            static_cast<std::uint32_t>(
                current_.virtual_registers.size())};
        current_.virtual_registers.push_back(mode);
        current_.virtual_register_assignments.push_back(std::nullopt);
        current_.rematerialized_immediates.push_back(std::nullopt);
        current_.virtual_register_classes.push_back(
            machine::VirtualRegisterClass::Vector);
        machine::StackSlot spill;
        spill.id = {static_cast<std::uint32_t>(
            current_.stack_slots.size())};
        spill.kind = machine::StackSlotKind::Spill;
        spill.size = mode_bytes(mode);
        spill.alignment = mode_alignment(mode);
        spill.location = definition->location;
        spill.name = "$v" + std::to_string(id.value);
        spill.spill_for = id;
        current_.stack_slots.push_back(std::move(spill));

        const auto high =
            machine::Register::virtual_register(id, mode);
        cached_high.emplace(constant_id, high);
        auto materialize = target_instruction(
            Opcode::VsplatConstant, definition->location);
        materialize.defs.push_back(high);
        materialize.operands.push_back(immediate_operand(
            high_halves.at(constant_id), 0, machine::i64));
        materialize.operands.push_back(definition->operands.back());
        materializers.push_back(std::move(materialize));
    }
    if (cached_high.empty()) return;

    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.opcode != Opcode::Vmul ||
                instruction.uses.size() != 2 ||
                instruction.operands.empty()) {
                continue;
            }
            for (const auto use : instruction.uses) {
                const auto found = cached_high.find(use.id);
                if (found == cached_high.end()) continue;
                instruction.uses.push_back(found->second);
                instruction.operands.insert(
                    instruction.operands.end() - 1,
                    register_operand(found->second));
                break;
            }
        }
    }
    auto& entry = current_.blocks[current_.entry.value];
    entry.instructions.insert(
        entry.instructions.begin() + static_cast<std::ptrdiff_t>(*position),
        std::make_move_iterator(materializers.begin()),
        std::make_move_iterator(materializers.end()));
}

void MachineLowerer::fold_vector_shift_immediates() {
    if (!options_.machine_combine) return;
    std::vector<const machine::Instruction*> definitions(
        current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.defs.size() == 1 &&
                instruction.defs.front().kind ==
                    machine::RegisterKind::Virtual &&
                instruction.defs.front().id < definitions.size()) {
                definitions[instruction.defs.front().id] = &instruction;
            }
        }
    }
    const auto splat_constant = [&](machine::Register value)
        -> std::optional<machine::ImmediateOperand> {
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= definitions.size()) {
            return std::nullopt;
        }
        const auto* definition = definitions[value.id];
        // A lane count survives a narrow register view and its
        // re-expansion unchanged.
        for (unsigned i = 0; i < 2 && definition && low_vector_view(*definition); ++i)
            definition = definitions[definition->uses.front().id];
        if (!definition) return std::nullopt;
        const machine::ImmediateOperand* immediate{};
        if (definition->opcode == Opcode::VsplatConstant &&
            !definition->operands.empty()) {
            immediate = std::get_if<machine::ImmediateOperand>(
                &definition->operands.front());
        } else if (definition->opcode == Opcode::Vsplat &&
                   definition->uses.size() == 1) {
            const auto scalar = definition->uses.front();
            const auto* scalar_definition =
                scalar.kind == machine::RegisterKind::Virtual &&
                        scalar.id < definitions.size()
                    ? definitions[scalar.id]
                    : nullptr;
            if (scalar_definition &&
                scalar_definition->opcode == Opcode::Constant &&
                !scalar_definition->operands.empty()) {
                immediate = std::get_if<machine::ImmediateOperand>(
                    &scalar_definition->operands.front());
            }
        }
        if (!immediate || immediate->high != 0 ||
            immediate->value > 255U) {
            return std::nullopt;
        }
        return *immediate;
    };
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            const bool shift = instruction.opcode == Opcode::Vshl ||
                instruction.opcode == Opcode::VshrS ||
                instruction.opcode == Opcode::VshrU;
            if (!shift || instruction.uses.size() != 2 ||
                instruction.operands.empty()) {
                continue;
            }
            const auto amount = splat_constant(instruction.uses[1]);
            if (!amount) continue;
            // The scalar qword fallback still reads the count vector.
            if (instruction.opcode == Opcode::VshrS && vector_shape(instruction).element_bits == 64 &&
                (preferred_vector_width(options_) < 512 || instruction.defs.front().mode.bits < 512 ||
                 !subtarget_.has_feature(Feature::Avx512f))) continue;
            const auto source = instruction.uses.front();
            const auto metadata = instruction.operands.back();
            instruction.uses = {source};
            instruction.operands = {
                register_operand(source), *amount, metadata};
        }
    }
}

void MachineLowerer::recognize_vector_byte_swaps() {
    if (!options_.vector_combine ||
        options_.code_model == CodeModel::Medium ||
        options_.code_model == CodeModel::Large) {
        return;
    }
    std::vector<const machine::Instruction*> definitions(
        current_.virtual_registers.size());
    const bool narrow_shifts = options_.optimize_for == OptimizationGoal::Speed &&
        !subtarget_.has_feature(Feature::Ssse3);
    std::vector<unsigned> reads(narrow_shifts ? definitions.size() : 0);
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            if (narrow_shifts) {
                for (const auto reg : instruction.uses)
                    if (reg.kind == machine::RegisterKind::Virtual) ++reads[reg.id];
            }
            if (instruction.defs.size() == 1 &&
                instruction.defs.front().kind ==
                    machine::RegisterKind::Virtual &&
                instruction.defs.front().id < definitions.size()) {
                definitions[instruction.defs.front().id] = &instruction;
            }
        }
    }
    const auto definition = [&](machine::Register value)
        -> const machine::Instruction* {
        return value.kind == machine::RegisterKind::Virtual &&
                       value.id < definitions.size()
            ? definitions[value.id] : nullptr;
    };
    const auto splat_constant = [&](machine::Register value)
        -> std::optional<std::uint64_t> {
        const auto* splat = definition(value);
        if (!splat) return std::nullopt;
        const machine::ImmediateOperand* immediate{};
        if (splat->opcode == Opcode::VsplatConstant &&
            !splat->operands.empty()) {
            immediate = std::get_if<machine::ImmediateOperand>(
                &splat->operands.front());
        } else if (splat->opcode == Opcode::Vsplat &&
                   splat->uses.size() == 1) {
            const auto* scalar = definition(splat->uses.front());
            if (scalar && scalar->opcode == Opcode::Constant &&
                !scalar->operands.empty()) {
                immediate = std::get_if<machine::ImmediateOperand>(
                    &scalar->operands.front());
            }
        }
        if (!immediate || immediate->high != 0) return std::nullopt;
        return immediate->value;
    };
    // A narrower packed shift discards bits at every lane boundary.
    // It can absorb a single-use mask that clears precisely those bits.
    const auto narrow_shift = [&](machine::Instruction& shift) {
        const bool left = shift.opcode == Opcode::Vshl;
        if ((!left && shift.opcode != Opcode::VshrU) || shift.uses.size() != 1 ||
            shift.defs.size() != 1 || shift.defs[0].mode.bits != 128 ||
            shift.operands.size() != 3) return;
        const auto* mask = definition(shift.uses[0]);
        if (!mask || mask->opcode != Opcode::Vand || mask->uses.size() != 2 ||
            reads[shift.uses[0].id] != 1) return;
        const auto* amount = std::get_if<machine::ImmediateOperand>(&shift.operands[1]);
        auto* lanes = std::get_if<machine::ImmediateOperand>(&shift.operands[2]);
        if (!amount || amount->high || !amount->value || !lanes ||
            (lanes->value != 32 && lanes->value != 64) || lanes->high != 128 / lanes->value)
            return;
        for (unsigned i = 0; i < 2; ++i) {
            const auto bits = splat_constant(mask->uses[i]);
            if (!bits) continue;
            const auto* splat = definition(mask->uses[i]);
            const auto* element = std::get_if<machine::ImmediateOperand>(&splat->operands.back());
            if (!element || element->value != lanes->value || element->high != lanes->high) continue;
            for (const unsigned width : {16U, 32U}) {
                if (width >= lanes->value || amount->value >= width) continue;
                const auto full = (UINT64_C(1) << width) - 1;
                const auto low = full >> amount->value;
                const auto repeated = (UINT64_MAX / full) * (left ? low : low << amount->value);
                const auto lane_mask = UINT64_MAX >> (64 - lanes->value);
                if ((*bits & lane_mask) != (repeated & lane_mask)) continue;
                shift.uses[0] = mask->uses[1 - i];
                shift.operands[0] = register_operand(shift.uses[0]);
                lanes->value = width;
                lanes->high = 128 / width;
                return;
            }
        }
    };
    const auto shifted_mask = [&](machine::Register result,
                                  machine::TargetOpcodeId shift_opcode,
                                  std::uint64_t mask)
        -> std::optional<machine::Register> {
        const auto* shift = definition(result);
        if (!shift || shift->opcode != shift_opcode ||
            shift->uses.size() != 1 || shift->operands.size() < 3) {
            return std::nullopt;
        }
        const auto* amount =
            std::get_if<machine::ImmediateOperand>(&shift->operands[1]);
        if (!amount || amount->high != 0 || amount->value != 8) {
            return std::nullopt;
        }
        const auto* bit_and = definition(shift->uses.front());
        if (!bit_and || bit_and->opcode != Opcode::Vand ||
            bit_and->uses.size() != 2) {
            return std::nullopt;
        }
        if (const auto right = splat_constant(bit_and->uses[1]);
            right && *right == mask) {
            return bit_and->uses[0];
        }
        if (const auto left = splat_constant(bit_and->uses[0]);
            left && *left == mask) {
            return bit_and->uses[1];
        }
        return std::nullopt;
    };
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            if (narrow_shifts) narrow_shift(instruction);
            if (instruction.opcode != Opcode::Vor ||
                instruction.uses.size() != 2 ||
                instruction.defs.size() != 1 ||
                instruction.operands.empty()) {
                continue;
            }
            const auto* shape =
                std::get_if<machine::ImmediateOperand>(
                    &instruction.operands.back());
            if (!shape || shape->value != 64 ||
                (shape->high & (1ULL << 32U)) != 0) {
                continue;
            }
            const auto bits = instruction.defs.front().mode.bits;
            if ((bits <= 128 &&
                 !subtarget_.has_feature(Feature::Ssse3)) ||
                (bits > 128 && bits <= 256 &&
                 !subtarget_.has_feature(Feature::Avx2)) ||
                (bits > 256 &&
                 !subtarget_.has_feature(Feature::Avx512bw))) {
                continue;
            }
            const auto match = [&](machine::Register left,
                                   machine::Register right)
                -> std::optional<machine::Register> {
                const auto low = shifted_mask(
                    left, Opcode::Vshl, UINT64_C(0x00ff00ff00ff00ff));
                const auto high = shifted_mask(
                    right, Opcode::VshrU, UINT64_C(0xff00ff00ff00ff00));
                return low && high && *low == *high ? low : std::nullopt;
            };
            auto source = match(
                instruction.uses[0], instruction.uses[1]);
            if (!source) {
                source = match(
                    instruction.uses[1], instruction.uses[0]);
            }
            if (!source) continue;
            const auto metadata = instruction.operands.back();
            instruction.opcode = Opcode::Vbswap16;
            instruction.uses = {*source};
            instruction.operands = {
                register_operand(*source), metadata};
        }
    }
}

void MachineLowerer::hoist_vector_byte_swap_masks() {
    if (!options_.vector_combine || options_.optimize_for != OptimizationGoal::Speed ||
        current_.entry.value >= current_.blocks.size()) {
        return;
    }
    std::unordered_map<unsigned, unsigned> counts;
    const auto depths = native::loop_depths(current_);
    for (const auto& block : current_.blocks) {
        if (!options_.expensive_optimizations && depths[block.id.value] == 0) continue;
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode == Opcode::Vbswap16 &&
                instruction.defs.size() == 1) {
                ++counts[instruction.defs.front().mode.bits];
            }
        }
    }
    if (counts.empty()) return;
    const auto position = insertion_points().entry;
    if (!position) return;
    for (const auto& [bits, count] : counts) {
        if (count < 2) continue;
        const auto found = std::find_if(
            current_.blocks.begin(), current_.blocks.end(),
            [&](const machine::Block& block) {
                return std::any_of(
                    block.instructions.begin(), block.instructions.end(),
                    [&](const machine::Instruction& instruction) {
                        return instruction.opcode == Opcode::Vbswap16 &&
                               instruction.defs.size() == 1 &&
                               instruction.defs.front().mode.bits == bits;
                    });
            });
        if (found == current_.blocks.end()) continue;
        const auto instruction_found = std::find_if(
            found->instructions.begin(), found->instructions.end(),
            [&](const machine::Instruction& instruction) {
                return instruction.opcode == Opcode::Vbswap16 &&
                       instruction.defs.size() == 1 &&
                       instruction.defs.front().mode.bits == bits;
            });
        const auto mode = instruction_found->defs.front().mode;
        const machine::VirtualRegisterId id{
            static_cast<std::uint32_t>(
                current_.virtual_registers.size())};
        current_.virtual_registers.push_back(mode);
        current_.virtual_register_assignments.push_back(std::nullopt);
        current_.rematerialized_immediates.push_back(std::nullopt);
        current_.virtual_register_classes.push_back(
            machine::VirtualRegisterClass::Vector);
        machine::StackSlot spill;
        spill.id = {static_cast<std::uint32_t>(
            current_.stack_slots.size())};
        spill.kind = machine::StackSlotKind::Spill;
        spill.size = mode_bytes(mode);
        spill.alignment = mode_alignment(mode);
        spill.location = instruction_found->location;
        spill.name = "$v" + std::to_string(id.value);
        spill.spill_for = id;
        current_.stack_slots.push_back(std::move(spill));
        const auto mask = machine::Register::virtual_register(id, mode);
        for (auto& block : current_.blocks) {
            for (auto& instruction : block.instructions) {
                if (instruction.opcode != Opcode::Vbswap16 ||
                    instruction.defs.size() != 1 ||
                    instruction.defs.front().mode.bits != bits) {
                    continue;
                }
                instruction.uses.push_back(mask);
                instruction.operands.insert(
                    instruction.operands.end() - 1,
                    register_operand(mask));
            }
        }
        auto materialize = target_instruction(
            Opcode::Vbswap16Mask, instruction_found->location);
        materialize.defs.push_back(mask);
        auto& entry = current_.blocks[current_.entry.value];
        entry.instructions.insert(entry.instructions.begin() + static_cast<std::ptrdiff_t>(*position),
                                  std::move(materialize));
    }
}

// An extension of a received value that its sender promoted the same
// way reads the carrier instead; up to the carrier's width it is the
// carrier. Narrow comparisons and loads have taken their extensions
// first. A truncation that nothing reads any more goes away.
void MachineLowerer::fold_promoted_extensions() {
    if (promoted_.empty()) return;
    bool changed = false;
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            if ((instruction.opcode != Opcode::Sext &&
                 instruction.opcode != Opcode::Zext) ||
                instruction.uses.size() != 1 || instruction.defs.size() != 1 ||
                instruction.uses.front().kind != machine::RegisterKind::Virtual) {
                continue;
            }
            const auto found = promoted_.find(instruction.uses.front().id);
            if (found == promoted_.end() ||
                found->second.promotion != (instruction.opcode == Opcode::Sext
                                                ? AbiExtensionKind::Sign
                                                : AbiExtensionKind::Zero)) {
                continue;
            }
            const auto carrier = found->second.carrier;
            const auto bits = instruction.defs.front().mode.bits;
            if (bits <= carrier.mode.bits) {
                instruction.opcode = bits == carrier.mode.bits
                    ? Opcode::Reinterpret : Opcode::Trunc;
            }
            instruction.uses.front() = carrier;
            instruction.operands.front() = register_operand(carrier);
            changed = true;
        }
    }
    if (!changed) return;
    propagate_machine_copies();
    std::vector<bool> read(current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual) read[use.id] = true;
            }
        }
    }
    for (auto& block : current_.blocks) {
        std::erase_if(block.instructions, [&](const machine::Instruction& value) {
            return value.opcode == Opcode::Trunc && value.defs.size() == 1 &&
                   value.defs.front().kind == machine::RegisterKind::Virtual &&
                   promoted_.contains(value.defs.front().id) &&
                   !read[value.defs.front().id];
        });
    }
}

void MachineLowerer::eliminate_dead_machine_values() {
    if (!options_.machine_dce && !hir_.function(current_.source).naked) return;
    const unsigned native_vector_bits =
        subtarget_.has_feature(Feature::Avx512f) ? 512U :
        subtarget_.has_feature(Feature::Avx2) ? 256U : 128U;
    // Values wider than an allocatable register still use implicit
    // chunked homes in the x86 emitter. Keep that target limitation out
    // of the common liveness algorithm as an explicit policy predicate.
    const auto implicitly_observable =
        [&](const machine::Register& definition) {
            if (definition.kind != machine::RegisterKind::Virtual ||
                definition.id >=
                    current_.virtual_register_classes.size()) {
                return false;
            }
            const auto value_class =
                current_.virtual_register_classes[definition.id];
            return value_class ==
                       machine::VirtualRegisterClass::Memory ||
                   (value_class ==
                        machine::VirtualRegisterClass::Vector &&
                    definition.mode.bits > native_vector_bits);
        };
    (void)native::eliminate_dead_definitions(
        current_, implicitly_observable);
}

void MachineLowerer::select_boundary_homes() {
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            const auto record_home = [&](std::size_t index) {
                if (std::get<machine::ImmediateOperand>(instruction.operands[index + 2]).value)
                    instruction.required_homes.push_back(
                        {std::get<machine::RegisterOperand>(instruction.operands[index]).value.id});
            };
            switch (decode_opcode(instruction.opcode)) {
            case Opcode::AbiMemoryCopy:
            case Opcode::AbiLoad: case Opcode::AbiStore: case Opcode::AbiAddress:
            case Opcode::AbiX87Push: case Opcode::AbiX87Pop:
                instruction.required_homes.clear();
                record_home(0);
                if (instruction.opcode == Opcode::AbiMemoryCopy) record_home(3);
                break;
            default: break;
            }
        }
    }
}

// Share the zero half of a series of unsigned unpacks. Create this
// operand after selecting rematerializable zeroes so it can keep a
// color until the last unpack. A single extension still uses a shift.
void MachineLowerer::share_unpack_zeros() {
    if (!options_.vector_combine || options_.optimize_for != OptimizationGoal::Speed) return;
    const auto extends = [&](const machine::Instruction& i) {
        return packed_word_extension(i, current_, subtarget_, options_) &&
               i.defs.front().mode.bits == 128 &&
               !std::get<machine::ImmediateOperand>(i.operands[1]).is_signed;
    };
    for (auto& block : current_.blocks) {
        auto& ops = block.instructions;
        const auto first = std::ranges::find_if(ops, extends);
        if (first == ops.end() || std::find_if(std::next(first), ops.end(), extends) == ops.end())
            continue;
        auto init = target_instruction(Opcode::VsplatConstant, first->location);
        const auto zeros = scalar_temporary(machine::i128, first->location, machine::VirtualRegisterClass::Vector);
        init.defs = {zeros};
        init.operands = {immediate_operand(0, 0, machine::i32), first->operands[2]};
        for (auto i = first; i != ops.end(); ++i) {
            if (!extends(*i)) continue;
            i->operands.push_back(register_operand(zeros));
            i->uses.push_back(zeros);
            if (std::get<machine::ImmediateOperand>(i->operands[1]).value != 32)
                append_fixed_clobber(*i, "xmm1", machine::i128);
        }
        ops.insert(first, std::move(init));
    }
}

void MachineLowerer::select_rematerialization() {
    select_boundary_homes();
    auto homes = native::required_allocation_homes(current_);
    // A lane at a variable index is read from the vector's home.
    for (const auto& block : current_.blocks)
        for (const auto& instruction : block.instructions)
            if (instruction.opcode == Opcode::Vextract && instruction.uses.size() == 2)
                homes.insert(instruction.uses.front().id);
    // An all-zero vector is a target zero idiom, not a value that needs a
    // long-lived register or spill home.  In particular, reductions often
    // feed this value through a phi once per outer-loop iteration; keeping
    // the original splat resident would raise pressure throughout the hot
    // inner loop.  Leave it unassigned and recreate it at each real use.
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.opcode == Opcode::ScalarClearFloat) {
                // The conversion can always form this merge input in its
                // destination. It should never buy a preserved SIMD color.
                const auto target = instruction.defs.front();
                current_.rematerialized_immediates[target.id] = {0, 0, target.mode, false};
                continue;
            }
            if (instruction.opcode != Opcode::VsplatConstant ||
                instruction.defs.size() != 1 ||
                instruction.defs.front().kind !=
                    machine::RegisterKind::Virtual ||
                instruction.operands.empty()) {
                continue;
            }
            const auto target = instruction.defs.front();
            const auto* immediate =
                std::get_if<machine::ImmediateOperand>(
                    &instruction.operands.front());
            if (!immediate || immediate->value != 0 ||
                immediate->high != 0 ||
                target.id >= current_.rematerialized_immediates.size() ||
                homes.contains(target.id)) {
                continue;
            }
            auto recipe = *immediate;
            recipe.mode = target.mode;
            recipe.is_signed = false;
            current_.rematerialized_immediates[target.id] = recipe;
            instruction.clobbers.clear();
        }
    }

    share_unpack_zeros();
    // A scalar floating literal is smaller as a RIP-relative constant
    // pool use than as a movabs/movq pair, and keeping it as an ordinary
    // SSA allocation artificially raises SIMD pressure across loops.
    // Medium and large data models cannot assume the pool is within a
    // signed 32-bit displacement, so retain their addressable fallback.
    if (!options_.rematerialize ||
        options_.code_model == CodeModel::Medium ||
        options_.code_model == CodeModel::Large ||
        manual_plans_.find(current_.source)) {
        return;
    }
    // Manual boundaries may require the address of an argument cell, and
    // x87 widening consumes an f32/f64 memory operand. Keep a home in
    // those uncommon cases until both boundaries are explicit Machine IR
    // copies with their own temporary-storage requirements.
    std::vector<bool> unsafe(current_.virtual_registers.size());
    std::vector<bool> arithmetic_reader(unsafe.size());
    for (const auto& block : current_.blocks)
        for (const auto& op : block.instructions)
            if (!optimizing_for_size(options_) && !subtarget_.has_feature(Feature::Avx) &&
                !op.uses.empty() && !scalar_float_arithmetic(op.opcode).empty()) {
                const auto first = op.uses.front();
                if (first.kind == machine::RegisterKind::Virtual)
                    arithmetic_reader[first.id] = true;
            }
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.kind == machine::InstructionKind::Call &&
                manual_plans_.find(instruction.direct_callee,
                                   instruction.call_signature)) {
                return;
            }
            // A destructive SSE reader and a PHI can both coalesce with
            // the literal. VEX arithmetic already has a separate result.
            const bool storage_boundary =
                instruction.kind == machine::InstructionKind::Call ||
                instruction.opcode == Opcode::Phi ||
                instruction.opcode == Opcode::Vphi;
            if (storage_boundary || instruction.opcode == Opcode::Fphi) {
                for (const auto& use : instruction.uses) {
                    if (use.kind == machine::RegisterKind::Virtual &&
                        use.id < unsafe.size() && (storage_boundary || arithmetic_reader[use.id])) {
                        unsafe[use.id] = true;
                    }
                }
            }
            const bool x87_conversion =
                (instruction.opcode == Opcode::Fextend ||
                 instruction.opcode == Opcode::Ftruncate) &&
                (std::any_of(
                     instruction.uses.begin(), instruction.uses.end(),
                     [](const machine::Register& value) {
                         return value.mode.bits == 80;
                     }) ||
                 std::any_of(
                     instruction.defs.begin(), instruction.defs.end(),
                     [](const machine::Register& value) {
                         return value.mode.bits == 80;
                     }));
            if (!x87_conversion) continue;
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < unsafe.size()) {
                    unsafe[use.id] = true;
                }
            }
        }
    }
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.opcode != Opcode::Fconstant ||
                instruction.defs.size() != 1 ||
                instruction.defs.front().kind !=
                    machine::RegisterKind::Virtual ||
                instruction.operands.size() != 1) {
                continue;
            }
            const auto target = instruction.defs.front();
            if (target.mode.bits != 32 && target.mode.bits != 64) {
                continue;
            }
            const auto* immediate =
                std::get_if<machine::ImmediateOperand>(
                    &instruction.operands.front());
            if (!immediate ||
                target.id >= current_.rematerialized_immediates.size() ||
                unsafe[target.id] || homes.contains(target.id)) {
                continue;
            }
            current_.rematerialized_immediates[target.id] = *immediate;
            // The defining operation now emits no code. Uses select a
            // zero idiom or literal-pool operand and own any scratches.
            instruction.clobbers.clear();
        }
    }
}

void MachineLowerer::fuse_vector_reductions() {
    if (!options_.vector_combine) return;

    const auto count = current_.virtual_registers.size();
    std::vector<unsigned> use_counts(count);
    std::vector<std::optional<machine::ImmediateOperand>> constants(count);
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < count) {
                    ++use_counts[use.id];
                }
            }
            if ((instruction.opcode == Opcode::Constant ||
                 instruction.opcode == Opcode::Fconstant) &&
                instruction.defs.size() == 1 &&
                instruction.defs.front().kind ==
                    machine::RegisterKind::Virtual &&
                instruction.operands.size() == 1) {
                if (const auto* immediate =
                        std::get_if<machine::ImmediateOperand>(
                            &instruction.operands.front())) {
                    constants[instruction.defs.front().id] = *immediate;
                }
            }
        }
    }

    const auto same_shape = [](const machine::ImmediateOperand& left,
                               const machine::ImmediateOperand& right) {
        return left.value == right.value && left.high == right.high &&
               left.mode == right.mode &&
               left.is_signed == right.is_signed;
    };
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> rewritten;
        rewritten.reserve(block.instructions.size());
        for (std::size_t index = 0;
             index < block.instructions.size();) {
            const auto dead_lane_constant = [&](std::size_t position) {
                if (position >= block.instructions.size()) return false;
                const auto& instruction = block.instructions[position];
                return instruction.opcode == Opcode::Constant &&
                       instruction.defs.size() == 1 &&
                       instruction.defs.front().kind ==
                           machine::RegisterKind::Virtual &&
                       instruction.defs.front().id < use_counts.size() &&
                       use_counts[instruction.defs.front().id] == 0;
            };
            auto first_position = index;
            while (dead_lane_constant(first_position)) ++first_position;
            if (first_position >= block.instructions.size()) {
                rewritten.push_back(std::move(block.instructions[index++]));
                continue;
            }
            const auto& first_extract =
                block.instructions[first_position];
            const auto* first_lane = first_extract.operands.size() >= 3
                ? std::get_if<machine::ImmediateOperand>(
                      &first_extract.operands[1])
                : nullptr;
            const auto* shape = first_extract.operands.size() >= 3
                ? std::get_if<machine::ImmediateOperand>(
                      &first_extract.operands[2])
                : nullptr;
            const unsigned lanes = shape
                ? static_cast<unsigned>(shape->high & 0xffffffffULL)
                : 0U;
            const unsigned element_bits = shape
                ? static_cast<unsigned>(shape->value)
                : 0U;
            const bool floating = shape &&
                (shape->high & (1ULL << 32U)) != 0;
            const bool supported_shape =
                lanes >= 2 &&
                first_extract.uses.size() == 1 &&
                first_extract.uses.front().mode.bits <= 512 &&
                (floating ||
                 first_extract.uses.front().mode.bits <= 128 ||
                 (first_extract.uses.front().mode.bits <= 256 &&
                  subtarget_.has_feature(Feature::Avx2)) ||
                 (first_extract.uses.front().mode.bits == 512 &&
                  subtarget_.has_feature(Feature::Avx512f) &&
                  (element_bits >= 32 ||
                   subtarget_.has_feature(Feature::Avx512bw)))) &&
                (element_bits == 8 || element_bits == 16 ||
                 element_bits == 32 || element_bits == 64) &&
                (!floating || element_bits == 64 ||
                 subtarget_.has_feature(Feature::Avx)) &&
                // Only the ordered expansion visits multiple vector registers.
                (!floating || !floating_reassociation(options_) ||
                 first_extract.uses.front().mode.bits <= (subtarget_.has_feature(Feature::Avx) ? 256U : 128U));
            if (first_extract.opcode != Opcode::Vextract ||
                !supported_shape || !first_lane ||
                first_lane->high != 0 || first_lane->value != 0 ||
                first_extract.uses.size() != 1 ||
                first_extract.defs.size() != 1) {
                rewritten.push_back(std::move(block.instructions[index++]));
                continue;
            }

            const auto vector = first_extract.uses.front();
            auto lane_one_position = first_position + 1U;
            while (dead_lane_constant(lane_one_position)) {
                ++lane_one_position;
            }
            const bool lane_one_follows =
                lane_one_position < block.instructions.size() &&
                block.instructions[lane_one_position].opcode ==
                    Opcode::Vextract;
            const auto first_operation_position = lane_one_follows
                ? lane_one_position + 1U : first_position + 1U;
            machine::TargetOpcodeId reduction_operation;
            std::optional<unsigned> extremum;
            if (floating) {
                reduction_operation = Opcode::Fadd;
                if (lane_one_follows && floating_reassociation(options_) &&
                    first_operation_position < block.instructions.size()) {
                    const auto predicate = block.instructions[first_operation_position].opcode;
                    if (predicate == Opcode::FcmpGt || predicate == Opcode::FcmpLt) {
                        extremum = predicate == Opcode::FcmpGt ? 1U : 0U;
                        reduction_operation = predicate;
                    }
                }
            } else if (first_operation_position <
                       block.instructions.size()) {
                const auto candidate =
                    block.instructions[first_operation_position].opcode;
                if (candidate == Opcode::Add || candidate == Opcode::Xor ||
                    candidate == Opcode::And || candidate == Opcode::Or) {
                    reduction_operation = candidate;
                } else if (lane_one_follows && element_bits <= 32 &&
                           (vector.mode.bits == 128 || vector.mode.bits == 256)) {
                    const bool sign = candidate == Opcode::CmpSlt || candidate == Opcode::CmpSgt;
                    const bool maximum = candidate == Opcode::CmpSgt || candidate == Opcode::CmpUgt;
                    if ((sign || maximum || candidate == Opcode::CmpUlt) &&
                        (subtarget_.has_feature(Feature::Sse41) || element_bits == 16 ||
                         (!sign && element_bits == 8))) {
                        extremum = (sign ? 2U : 0U) | (maximum ? 1U : 0U);
                        reduction_operation = candidate;
                    }
                }
            }
            bool matches = reduction_operation.valid() &&
                           vector.kind == machine::RegisterKind::Virtual &&
                           vector.id < count &&
                           vector.mode.bits == lanes * element_bits &&
                           use_counts[vector.id] >= lanes;
            machine::Register initial{};
            machine::Register previous{};
            machine::Register final{};
            auto cursor = first_position;
            unsigned first_add_lane{};
            // Integer reassociation may already have folded `0 + lane0`
            // to lane0. Preserve that legal simplification and start the
            // explicit add chain at lane 1.
            if ((!floating || floating_reassociation(options_)) &&
                lane_one_follows) {
                    initial = first_extract.defs.front();
                    previous = initial;
                    final = initial;
                    cursor = lane_one_position;
                    first_add_lane = 1;
            }
            // Reassociation can combine the extracts in a tree. Each
            // partial must feed its parent exactly once, and the
            // expansion borrows the input vector. Other work, such as a
            // counter that shares a lane number, may stand between.
            bool tree = false;
            std::vector<std::size_t> between;
            if (!floating && !extremum &&
                vector.kind == machine::RegisterKind::Virtual && use_counts[vector.id] == lanes &&
                vector.mode.bits == lanes * element_bits && std::has_single_bit(lanes)) {
                std::unordered_set<std::uint32_t> partials;
                machine::TargetOpcodeId operation;
                const auto partial = [&](const auto& use) {
                    return use.kind == machine::RegisterKind::Virtual && partials.contains(use.id);
                };
                unsigned lane = 0;
                auto at = first_position;
                auto result = first_extract.defs.front();
                for (; at < block.instructions.size() && between.size() < 16 &&
                       (lane < lanes || partials.size() > 1); ++at) {
                    const auto& node = block.instructions[at];
                    if (node.opcode == Opcode::Vextract && node.uses.size() == 1 && node.uses.front() == vector) {
                        if (node.defs.size() != 1 || node.operands.size() != 3) break;
                        const auto* number = std::get_if<machine::ImmediateOperand>(&node.operands[1]);
                        const auto* form = std::get_if<machine::ImmediateOperand>(&node.operands[2]);
                        result = node.defs.front();
                        if (!number || number->high || number->value != lane || !form ||
                            !same_shape(*shape, *form) || result.kind != machine::RegisterKind::Virtual ||
                            result.mode.bits != element_bits || use_counts[result.id] != 1) break;
                        partials.insert(result.id);
                        ++lane;
                        continue;
                    }
                    if (std::ranges::none_of(node.uses, partial)) {
                        // The reduction clobbers fixed registers.
                        if (std::ranges::any_of(node.defs, [](const auto& def) {
                                return def.kind == machine::RegisterKind::Physical;
                            })) break;
                        if (!dead_lane_constant(at)) between.push_back(at);
                        continue;
                    }
                    if (!operation.valid() && (node.opcode == Opcode::Add || node.opcode == Opcode::And ||
                                               node.opcode == Opcode::Or || node.opcode == Opcode::Xor))
                        operation = node.opcode;
                    if (!operation.valid() || node.opcode != operation || node.uses.size() != 2 ||
                        node.defs.size() != 1 || node.uses[0] == node.uses[1] ||
                        !std::ranges::all_of(node.uses, partial) ||
                        node.defs.front().kind != machine::RegisterKind::Virtual ||
                        node.defs.front().mode.bits != element_bits) break;
                    result = node.defs.front();
                    if ((lane < lanes || partials.size() > 2) && use_counts[result.id] != 1) break;
                    partials.erase(node.uses[0].id);
                    partials.erase(node.uses[1].id);
                    partials.insert(result.id);
                }
                tree = lane == lanes && partials.size() == 1;
                if (tree) {
                    reduction_operation = operation;
                    initial = first_extract.defs.front();
                    first_add_lane = 1;
                    final = result;
                    matches = true;
                    cursor = at;
                } else {
                    between.clear();
                }
            }
            const auto single_use = [&](machine::Register reg) {
                return reg.kind == machine::RegisterKind::Virtual && reg.id < count && use_counts[reg.id] == 1;
            };
            if (extremum && (initial.kind != machine::RegisterKind::Virtual || initial.id >= count ||
                             use_counts[initial.id] != 2 || initial.mode.bits != element_bits)) matches = false;
            for (unsigned lane = first_add_lane;
                 !tree && matches && lane < lanes; ++lane) {
                while (dead_lane_constant(cursor)) ++cursor;
                if (cursor + 1 >= block.instructions.size()) {
                    matches = false;
                    break;
                }
                const auto& extract =
                    block.instructions[cursor];
                const auto& add =
                    block.instructions[cursor + 1U];
                const auto* lane_operand = extract.operands.size() >= 3
                    ? std::get_if<machine::ImmediateOperand>(
                          &extract.operands[1])
                    : nullptr;
                const auto* lane_shape = extract.operands.size() >= 3
                    ? std::get_if<machine::ImmediateOperand>(
                          &extract.operands[2])
                    : nullptr;
                matches = extract.opcode == Opcode::Vextract &&
                          extract.uses.size() == 1 &&
                          extract.uses.front() == vector &&
                          extract.defs.size() == 1 && lane_operand &&
                          lane_operand->high == 0 &&
                          lane_operand->value == lane && lane_shape &&
                          same_shape(*shape, *lane_shape) &&
                          extract.defs.front().kind ==
                              machine::RegisterKind::Virtual &&
                          extract.defs.front().id < count &&
                          use_counts[extract.defs.front().id] == (extremum ? 2U : 1U) &&
                          add.opcode == reduction_operation &&
                          add.uses.size() == 2 && add.defs.size() == 1;
                if (!matches) break;
                if (extremum) {
                    // A lane and the previous partial both feed
                    // exactly their comparison and its select.
                    if (cursor + 2 >= block.instructions.size()) { matches = false; break; }
                    const auto& select = block.instructions[cursor + 2];
                    matches = extract.defs.front().mode.bits == element_bits &&
                              add.uses[0] == extract.defs.front() && add.uses[1] == previous &&
                              single_use(add.defs.front()) &&
                              select.opcode == (floating ? Opcode::Fselect : Opcode::Select) &&
                              select.uses.size() == 3 && select.defs.size() == 1 &&
                              select.uses[0] == add.defs.front() && select.uses[1] == add.uses[0] &&
                              select.uses[2] == previous;
                    if (!matches) break;
                    final = previous = select.defs.front();
                    matches = final.mode.bits == element_bits && (lane + 1 == lanes ||
                              (final.kind == machine::RegisterKind::Virtual && final.id < count &&
                               use_counts[final.id] == 2));
                    cursor += 3U;
                    continue;
                }
                if (add.uses[1] != extract.defs.front()) { matches = false; break; }
                if (lane == 0) {
                    initial = add.uses.front();
                } else {
                    matches = add.uses.front() == previous &&
                              previous.kind ==
                                  machine::RegisterKind::Virtual &&
                              previous.id < count &&
                              use_counts[previous.id] == 1;
                }
                previous = add.defs.front();
                final = add.defs.front();
                cursor += 2U;
            }
            if (!matches) {
                rewritten.push_back(std::move(block.instructions[index++]));
                continue;
            }

            machine::TargetOpcodeId reduction_opcode;
            if (extremum) {
                reduction_opcode = Opcode::VreduceExtremum;
            } else if (floating && !floating_reassociation(options_)) {
                reduction_opcode = Opcode::VreduceAddOrdered;
            } else if (reduction_operation == Opcode::Fadd ||
                       reduction_operation == Opcode::Add) {
                reduction_opcode = Opcode::VreduceAdd;
            } else if (reduction_operation == Opcode::Xor) {
                reduction_opcode = Opcode::VreduceXor;
            } else if (reduction_operation == Opcode::And) {
                reduction_opcode = Opcode::VreduceAnd;
            } else {
                reduction_opcode = Opcode::VreduceOr;
            }
            machine::Instruction reduction = target_instruction(
                reduction_opcode, first_extract.location);
            reduction.inline_site = first_extract.inline_site;
            // A zero seed is the identity of ADD, XOR, and OR, which
            // then drop it; it absorbs an AND.
            const bool zero_initial =
                reduction_opcode != Opcode::VreduceAnd &&
                initial.kind == machine::RegisterKind::Virtual &&
                initial.id < constants.size() && constants[initial.id] &&
                constants[initial.id]->value == 0 &&
                constants[initial.id]->high == 0;
            const bool lane_zero_initial = first_add_lane == 1;
            if (extremum) {
                reduction.operands.push_back(immediate_operand(*extremum, 0, machine::i8));
                if (element_bits == 16 && *extremum < 2 && !subtarget_.has_feature(Feature::Sse41))
                    append_fixed_clobber(reduction, "xmm0", machine::i128);
            } else if (zero_initial) {
                reduction.operands.push_back(*constants[initial.id]);
            } else if (lane_zero_initial) {
                reduction.operands.push_back(
                    immediate_operand(0, 0, initial.mode));
            } else {
                reduction.operands.push_back(register_operand(initial));
                reduction.uses.push_back(initial);
            }
            reduction.operands.push_back(register_operand(vector));
            reduction.operands.push_back(*shape);
            reduction.uses.push_back(vector);
            reduction.defs.push_back(final);
            if (!floating) append_fixed_clobber(reduction, "xmm1", machine::i128);
            for (const auto name : {"xmm2", "xmm3"}) {
                if (name == std::string_view("xmm3") &&
                    (reduction_opcode != Opcode::VreduceAddOrdered || vector.mode.bits <= 128)) {
                    continue;
                }
                if (const auto* scratch = find_register_view(name)) {
                    reduction.clobbers.push_back(machine::Register::physical_register(
                        {scratch->storage_id}, machine::i128));
                }
            }
            for (const auto at : between) rewritten.push_back(std::move(block.instructions[at]));
            rewritten.push_back(std::move(reduction));
            index = cursor;
        }
        block.instructions = std::move(rewritten);
    }
}

} // namespace cross::x86_64
