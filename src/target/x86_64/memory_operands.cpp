// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/variable_locations.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/expansion_audit.hpp"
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
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

// A splat of a scalar floating load broadcasts from memory, and a store
// of a floating lane stores it from its vector: VBROADCASTSS, VMOVDDUP,
// or VBROADCASTSD; VMOVSS, VMOVSD, VEXTRACTPS, or VMOVHPS. Only a
// VINSERTPS or VPINSRB memory operand can delay the original read.
void MachineLowerer::fold_vector_lane_memory() {
    if (!options_.fold_memory_operands ||
        !subtarget_.has_feature(Feature::Avx)) {
        return;
    }
    std::vector<unsigned> uses(current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
        }
    }
    const auto single_use = [&](const machine::Register& value) {
        return value.kind == machine::RegisterKind::Virtual &&
               value.id < uses.size() && uses[value.id] == 1;
    };
    struct Shape {
        unsigned element_bits{};
        bool floating{};
    };
    // The vector metadata is an instruction's last immediate.
    const auto vector_shape = [](const machine::Instruction& value) {
        for (auto operand = value.operands.rbegin();
             operand != value.operands.rend(); ++operand) {
            if (const auto* metadata =
                    std::get_if<machine::ImmediateOperand>(&*operand)) {
                return Shape{static_cast<unsigned>(metadata->value),
                             (metadata->high & (1ULL << 32U)) != 0};
            }
        }
        return Shape{};
    };
    for (auto& block : current_.blocks) {
        std::unordered_map<std::uint32_t, std::size_t> definitions;
        std::unordered_set<std::size_t> removed;
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            auto& instruction = block.instructions[index];
            const auto defining = [&](const machine::Register& value)
                -> machine::Instruction* {
                if (!single_use(value)) return nullptr;
                const auto found = definitions.find(value.id);
                if (found == definitions.end() ||
                    removed.contains(found->second)) {
                    return nullptr;
                }
                return &block.instructions[found->second];
            };
            // Delay a private scalar read to its insertion only if
            // there is no intervening write, trap or other effect.
            if (instruction.opcode == Opcode::Vinsert && instruction.uses.size() == 2 &&
                instruction.defs.size() == 1 && instruction.defs.front().mode.bits == 128 &&
                !instruction.patch && std::holds_alternative<machine::ImmediateOperand>(instruction.operands[1])) {
                const auto scalar = instruction.uses.back();
                const auto* load = defining(scalar);
                const auto shape = vector_shape(instruction);
                const bool byte = !shape.floating && shape.element_bits == 8 &&
                    subtarget_.has_feature(Feature::Sse41);
                const bool single = shape.floating && shape.element_bits == 32;
                const bool pointer = load && ((single && load->opcode == Opcode::FpointerLoad) ||
                                               (byte && load->opcode == Opcode::PointerLoad));
                const bool indexed = load && ((single && load->opcode == Opcode::FindexedLoad) ||
                                               (byte && load->opcode == Opcode::IndexedLoad));
                if ((pointer || indexed) && !load->has_side_effects && !load->is_volatile_access &&
                    !load->patch && load->defs.size() == 1 && load->defs.front().mode.bits == shape.element_bits &&
                    std::none_of(load + 1, static_cast<const machine::Instruction*>(&instruction),
                        [](const auto& between) {
                            return between.may_store || between.may_trap || between.has_side_effects ||
                                between.is_volatile_access || between.kind == machine::InstructionKind::Call;
                        })) {
                    const auto input = instruction.uses.front();
                    const auto lane = instruction.operands[1];
                    const auto metadata = instruction.operands.back();
                    instruction.uses = load->uses;
                    instruction.uses.push_back(input);
                    instruction.operands = load->operands;
                    if (indexed && instruction.operands.size() < 3)
                        instruction.operands.push_back(immediate_operand(shape.element_bits / 8, 0, machine::i64));
                    if (instruction.operands.size() < (pointer ? 2U : 4U))
                        instruction.operands.push_back(immediate_operand(0, 0, machine::i64));
                    instruction.operands.push_back(register_operand(input));
                    instruction.operands.push_back(lane);
                    instruction.operands.push_back(metadata);
                    instruction.opcode = pointer ? Opcode::VinsertPointer : Opcode::VinsertIndexed;
                    instruction.memory = load->memory;
                    instruction.may_load = true;
                    instruction.may_trap |= load->may_trap;
                    removed.insert(definitions.at(scalar.id));
                }
            }
            if (instruction.opcode == Opcode::Vsplat &&
                instruction.defs.size() == 1 &&
                instruction.uses.size() == 1 && instruction.operands.size() == 2) {
                const auto shape = vector_shape(instruction);
                const auto bits = instruction.defs.front().mode.bits;
                auto* load = defining(instruction.uses.front());
                const bool pointer =
                    load && load->opcode == Opcode::FpointerLoad;
                const bool indexed =
                    load && load->opcode == Opcode::FindexedLoad;
                if ((pointer || indexed) && shape.floating &&
                    (shape.element_bits == 32 ||
                     shape.element_bits == 64) &&
                    (bits == 128 || bits == 256) &&
                    load->defs.size() == 1 &&
                    load->defs.front().mode.bits == shape.element_bits &&
                    !load->has_side_effects && !load->patch) {
                    // The scale and displacement are explicit, the
                    // shape follows them.
                    if (indexed && load->operands.size() < 3U) {
                        load->operands.push_back(machine::ImmediateOperand{
                            mode_bytes(load->defs.front().mode), 0,
                            machine::i64, false});
                    }
                    if (load->operands.size() < (pointer ? 2U : 4U)) {
                        load->operands.push_back(machine::ImmediateOperand{
                            0, 0, machine::i64, true});
                    }
                    load->operands.push_back(instruction.operands.back());
                    load->opcode = pointer ? Opcode::VbroadcastPointer
                                           : Opcode::VbroadcastIndexed;
                    load->defs = instruction.defs;
                    definitions.erase(instruction.uses.front().id);
                    definitions[instruction.defs.front().id] =
                        static_cast<std::size_t>(load - block.instructions.data());
                    removed.insert(index);
                    continue;
                }
            }
            const bool pointer_store =
                instruction.opcode == Opcode::FpointerStore &&
                instruction.uses.size() == 2;
            const bool indexed_store =
                instruction.opcode == Opcode::FindexedStore &&
                instruction.uses.size() == 3 &&
                instruction.operands.size() >= 4;
            if (pointer_store || indexed_store) {
                const auto source = instruction.uses.back();
                auto* extract = defining(source);
                const auto* lane = extract && extract->opcode ==
                                                  Opcode::Vextract &&
                                           extract->operands.size() >= 2
                    ? std::get_if<machine::ImmediateOperand>(
                          &extract->operands[1])
                    : nullptr;
                if (lane && extract->uses.size() == 1) {
                    const auto shape = vector_shape(*extract);
                    const auto vector = extract->uses.front();
                    // The store keeps its place and width, so even a
                    // volatile one may store the lane directly.
                    if (shape.floating &&
                        (shape.element_bits == 32 ||
                         shape.element_bits == 64) &&
                        source.mode.bits == shape.element_bits &&
                        lane->high == 0 &&
                        lane->value * shape.element_bits < 128 &&
                        (vector.mode.bits == 128 ||
                         vector.mode.bits == 256) &&
                        (shape.element_bits == 64 || lane->value == 0 ||
                         subtarget_.has_feature(Feature::Sse41))) {
                        const auto fixed = pointer_store ? 2U : 4U;
                        while (instruction.operands.size() < fixed + 1U) {
                            instruction.operands.push_back(
                                machine::ImmediateOperand{0, 0,
                                                          machine::i64,
                                                          true});
                        }
                        instruction.uses.back() = vector;
                        instruction.operands[pointer_store ? 1U : 2U] =
                            machine::RegisterOperand{vector};
                        instruction.operands.push_back(*lane);
                        instruction.operands.push_back(
                            extract->operands.back());
                        instruction.opcode =
                            pointer_store ? Opcode::VlaneStorePointer
                                          : Opcode::VlaneStoreIndexed;
                        append_fixed_clobber(instruction, "xmm0",
                                             machine::i128);
                        removed.insert(static_cast<std::size_t>(
                            extract - block.instructions.data()));
                    }
                }
            }
            for (const auto& definition : instruction.defs) {
                if (definition.kind == machine::RegisterKind::Virtual) {
                    definitions[definition.id] = index;
                }
            }
        }
        if (removed.empty()) continue;
        std::vector<machine::Instruction> kept;
        kept.reserve(block.instructions.size() - removed.size());
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            if (!removed.contains(index)) {
                kept.push_back(std::move(block.instructions[index]));
            }
        }
        block.instructions = std::move(kept);
    }
}

void MachineLowerer::fold_vector_memory_operands() {
    if (!options_.fold_memory_operands) return;
    std::vector<unsigned> uses(current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
        }
    }
    for (auto& block : current_.blocks) {
        std::unordered_map<std::uint32_t, std::size_t> definitions;
        for (std::size_t index = 0;
             index < block.instructions.size(); ++index) {
            for (const auto& definition :
                 block.instructions[index].defs) {
                if (definition.kind ==
                    machine::RegisterKind::Virtual) {
                    definitions[definition.id] = index;
                }
            }
        }
        std::unordered_set<std::size_t> removed;
        for (std::size_t index = 0;
             index < block.instructions.size(); ++index) {
            auto& consumer = block.instructions[index];
            if (consumer.defs.size() != 1 || consumer.uses.size() != 2 ||
                consumer.operands.size() < 3 || consumer.patch) continue;
            const auto shape = vector_shape(consumer);
            if (shape.floating) {
                if (consumer.opcode != Opcode::Vadd && consumer.opcode != Opcode::Vsub &&
                    consumer.opcode != Opcode::Vmul && consumer.opcode != Opcode::Vsdiv) continue;
                // Keep contraction available to the multiply-add selector.
                if (floating_contraction(options_) && subtarget_.has_feature(Feature::Fma) &&
                    (consumer.opcode == Opcode::Vmul || consumer.opcode == Opcode::Vadd)) continue;
                if (floating_operation_width(subtarget_, options_, consumer.defs.front()) !=
                    consumer.defs.front().mode.bits) continue;
            } else if (consumer.opcode != Opcode::Vadd && consumer.opcode != Opcode::Vxor) {
                continue;
            }
            const auto width = consumer.defs.front().mode.bits;
            if (width < 128) continue;
            const bool vex = shape.floating ? subtarget_.has_feature(Feature::Avx)
                                            : vex_packed_integer_form(subtarget_, 128);
            // Keep FP operand order, including the choice of NaN payload.
            for (std::size_t memory_index = shape.floating || !vex ? 1U : 0U;
                 memory_index < 2; ++memory_index) {
                const auto loaded = consumer.uses[memory_index];
                if (loaded.kind != machine::RegisterKind::Virtual ||
                    loaded.id >= uses.size() || uses[loaded.id] != 1) {
                    continue;
                }
                const auto found = definitions.find(loaded.id);
                if (found == definitions.end() ||
                    found->second >= index ||
                    removed.contains(found->second)) {
                    continue;
                }
                const auto& load = block.instructions[found->second];
                if (load.has_side_effects || load.patch || load.defs.size() != 1 ||
                    (!vex && load.may_be_unaligned)) continue;
                const bool incoming = load.opcode == Opcode::IncomingLoad;
                const bool pointer = load.opcode == Opcode::VpointerLoad;
                if (pointer && load.may_be_unaligned) continue;
                if (!incoming && !pointer) {
                    // A scalar index can change the alignment of a
                    // naturally aligned base by as little as one byte.
                    if (!vex || load.opcode != Opcode::VindexedLoad || load.uses.size() != 2 ||
                        load.operands.size() < 3 || load.operands.size() > 4) continue;
                    const auto* scale = std::get_if<machine::ImmediateOperand>(&load.operands[2]);
                    if (!scale || (scale->value != 1 && scale->value != 2 &&
                                   scale->value != 4 && scale->value != 8)) continue;
                }
                const bool crosses_write = std::any_of(
                    block.instructions.begin() +
                        static_cast<std::ptrdiff_t>(found->second + 1),
                    block.instructions.begin() +
                        static_cast<std::ptrdiff_t>(index),
                    [&](const machine::Instruction& between) {
                        return (shape.floating && between.may_trap) || between.may_store ||
                               between.has_side_effects ||
                               between.kind ==
                                   machine::InstructionKind::Call;
                    });
                if (crosses_write) continue;

                const auto other = consumer.uses[1 - memory_index];
                const auto metadata = consumer.operands.back();
                consumer.uses = {other};
                consumer.operands = {machine::RegisterOperand{other}};
                if (incoming) {
                    const auto offset = std::get<machine::ImmediateOperand>(load.operands[0]).value;
                    consumer.operands.push_back(machine::AbiStackOperand{
                        machine::AbiStackArea::Incoming, static_cast<std::uint32_t>(offset)});
                } else {
                    for (const auto reg : load.uses) consumer.uses.push_back(reg);
                    for (const auto& operand : load.operands) consumer.operands.push_back(operand);
                    if (load.operands.size() == (pointer ? 1U : 3U))
                        consumer.operands.push_back(machine::ImmediateOperand{0, 0, machine::i64, true});
                }
                consumer.operands.push_back(metadata);
                consumer.memory = load.memory;
                consumer.may_trap |= load.may_trap;
                consumer.may_load = true;
                removed.insert(found->second);
                break;
            }
        }
        if (removed.empty()) continue;
        std::vector<machine::Instruction> compact;
        compact.reserve(block.instructions.size() - removed.size());
        for (std::size_t index = 0;
             index < block.instructions.size(); ++index) {
            if (!removed.contains(index)) {
                compact.push_back(
                    std::move(block.instructions[index]));
            }
        }
        block.instructions = std::move(compact);
    }
}

void MachineLowerer::narrow_comparisons() {
    if (!options_.machine_combine) return;
    std::unordered_map<std::uint32_t, machine::Instruction*> definitions;
    std::vector<unsigned> comparisons(current_.virtual_registers.size());
    const bool speed = options_.optimize_for == OptimizationGoal::Speed;
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.defs.size() == 1 &&
                instruction.defs[0].kind == machine::RegisterKind::Virtual) {
                definitions[instruction.defs.front().id] = &instruction;
            }
            if (speed && has_property(instruction.opcode, OpcodeProperty::Comparison)) {
                for (const auto use : instruction.uses)
                    if (use.kind == machine::RegisterKind::Virtual) ++comparisons[use.id];
            }
        }
    }
    std::optional<std::vector<unsigned>> reads;
    const auto narrow_predicate = [](machine::TargetOpcodeId opcode, bool zero) {
        if (zero) {
            switch (decode_opcode(opcode)) {
            case Opcode::CmpSlt: return machine::TargetOpcodeId{Opcode::CmpUlt};
            case Opcode::CmpSle: return machine::TargetOpcodeId{Opcode::CmpUle};
            case Opcode::CmpSgt: return machine::TargetOpcodeId{Opcode::CmpUgt};
            case Opcode::CmpSge: return machine::TargetOpcodeId{Opcode::CmpUge};
            default: break;
            }
        }
        return opcode;
    };
    const auto test_extended_load = [&](machine::Instruction& compare,
                                        const machine::Instruction& extension,
                                        machine::TargetOpcodeId predicate,
                                        std::uint64_t threshold, std::uint64_t maximum) {
        const auto wide = extension.defs.front();
        const auto source = extension.uses.front();
        if (!speed || (wide.mode.bits != 32 && wide.mode.bits != 64) ||
            source.kind != machine::RegisterKind::Virtual ||
            comparisons[wide.id] != 1 || extension.patch) return false;

        const bool upper = predicate == Opcode::CmpUge || predicate == Opcode::CmpUgt;
        const bool lower = predicate == Opcode::CmpUlt || predicate == Opcode::CmpUle;
        const auto bound = threshold + (predicate == Opcode::CmpUgt || predicate == Opcode::CmpUle);
        if ((!upper && !lower) || !std::has_single_bit(bound) || bound > maximum) return false;

        const auto load = definitions.find(source.id);
        if (load == definitions.end() || load->second->patch) return false;
        const auto opcode = load->second->opcode;
        if (opcode != Opcode::Load && opcode != Opcode::GlobalLoad &&
            opcode != Opcode::PointerLoad && opcode != Opcode::IndexedLoad) return false;
        if (!reads) reads = allocated_value_reads(current_);
        if ((*reads)[source.id] != 1 || (*reads)[wide.id] <= 1) return false;

        const auto issue = [&](std::string_view mnemonic) {
            const auto id = find_instruction_cost(subtarget_.target(), mnemonic);
            return id ? subtarget_.instruction_cost(*id).issue : 1U;
        };
        const bool byte = source.mode.bits == 8;
        if (issue(byte ? "testb" : "testw") > issue(byte ? "cmpb" : "cmpw")) return false;

        // Keep the load's only raw use in the extension so selection can fold it.
        // TEST only reads the memory value's bits at or above the bound.
        compare.opcode = upper ? Opcode::TestNeImm : Opcode::TestEqImm;
        compare.uses = {wide};
        compare.operands = {machine::RegisterOperand{wide},
            machine::ImmediateOperand{maximum & ~(bound - 1), 0, wide.mode, false}};
        return true;
    };
    // Equal extensions preserve equality and the corresponding order.
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            if (!has_property(instruction.opcode, OpcodeProperty::Comparison) ||
                has_property(instruction.opcode, OpcodeProperty::Floating) ||
                has_property(instruction.opcode, OpcodeProperty::Vector) ||
                instruction.uses.size() != 2 || instruction.patch ||
                instruction.uses[0].kind != machine::RegisterKind::Virtual ||
                instruction.uses[1].kind != machine::RegisterKind::Virtual) continue;
            const auto left = definitions.find(instruction.uses[0].id);
            const auto right = definitions.find(instruction.uses[1].id);
            if (left == definitions.end() || right == definitions.end()) continue;
            const auto& a = *left->second;
            const auto& b = *right->second;
            if ((a.opcode == Opcode::Zext || a.opcode == Opcode::Sext) &&
                a.uses.size() == 1 &&
                (a.uses[0].mode.bits == 8 || a.uses[0].mode.bits == 16) &&
                b.opcode == Opcode::Constant && b.operands.size() == 1) {
                const auto* constant = std::get_if<machine::ImmediateOperand>(
                    &b.operands[0]);
                const bool zero = a.opcode == Opcode::Zext;
                const auto bits = a.uses[0].mode.bits;
                const auto maximum = (std::uint64_t{1} << (bits - !zero)) - 1;
                if (constant && constant->high == 0 && constant->value <= maximum) {
                    const auto predicate = narrow_predicate(instruction.opcode, zero);
                    if (zero && test_extended_load(instruction, a, predicate,
                                                   constant->value, maximum))
                        continue;
                    instruction.opcode = immediate_opcode(predicate);
                    instruction.uses = a.uses;
                    instruction.operands = {machine::RegisterOperand{a.uses[0]},
                        machine::ImmediateOperand{constant->value, 0,
                                                   a.uses[0].mode, !zero}};
                    continue;
                }
            }
            if ((a.opcode != Opcode::Zext && a.opcode != Opcode::Sext) ||
                a.opcode != b.opcode || a.uses.size() != 1 ||
                b.uses.size() != 1 || a.uses[0].mode != b.uses[0].mode ||
                (a.uses[0].mode.bits != 8 && a.uses[0].mode.bits != 16)) continue;
            instruction.opcode = narrow_predicate(
                instruction.opcode, a.opcode == Opcode::Zext);
            instruction.uses = {a.uses[0], b.uses[0]};
            instruction.operands = {machine::RegisterOperand{a.uses[0]},
                                    machine::RegisterOperand{b.uses[0]}};
        }
    }
    eliminate_dead_machine_values();
}

void MachineLowerer::fold_narrow_loads() {
    if (!options_.machine_combine) return;
    std::unordered_map<std::uint32_t, machine::Instruction*> definitions;
    std::unordered_set<const machine::Instruction*> merged;
    std::vector<unsigned> uses(current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto reg : instruction.uses) {
                if (reg.kind == machine::RegisterKind::Virtual) ++uses[reg.id];
            }
        }
    }
    std::unordered_map<std::uint32_t, machine::Instruction*> zero_tests;
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.defs.size() == 1 &&
                instruction.defs[0].kind == machine::RegisterKind::Virtual) {
                definitions[instruction.defs[0].id] = &instruction;
            }
            const bool tests = instruction.kind == machine::InstructionKind::ConditionalBranch
                ? instruction.uses.size() == 1
                : instruction.opcode == Opcode::Select && instruction.uses.size() == 3 &&
                      instruction.uses[0] != instruction.uses[1] && instruction.uses[0] != instruction.uses[2];
            if (tests && !instruction.patch && instruction.operands.size() >= 2 &&
                instruction.uses[0].kind == machine::RegisterKind::Virtual &&
                (instruction.condition_predicate == Opcode::CmpEqImm ||
                 instruction.condition_predicate == Opcode::CmpNeImm)) {
                const auto* imm = std::get_if<machine::ImmediateOperand>(
                    instruction.opcode == Opcode::Select ? &instruction.operands[1] : &instruction.operands.back());
                if (imm && !imm->value && !imm->high)
                    zero_tests[instruction.uses[0].id] = &instruction;
            }
        }
    }
    // An incoming value used only for the truth of a PHI need
    // not have a canonical representation. Its PHI loses that
    // guarantee too if any incoming path supplies a mask.
    std::unordered_map<std::uint32_t, std::uint32_t> truth_inputs;
    std::vector<bool> noncanonical(uses.size());
    for (const auto& [id, test] : zero_tests) {
        const auto found = definitions.find(id);
        if (uses[id] != 1 || found == definitions.end()) continue;
        const auto& phi = *found->second;
        if (phi.opcode != Opcode::Phi || phi.patch) continue;
        for (auto input : phi.uses)
            if (input.kind == machine::RegisterKind::Virtual && uses[input.id] == 1)
                truth_inputs.emplace(input.id, id);
    }
    const bool load_float_bits = optimizing_for_size(options_) && options_.fold_memory_operands;
    for (auto& block : current_.blocks) {
        for (auto& extension : block.instructions) {
            const bool reinterpret = load_float_bits && extension.opcode == Opcode::Reinterpret;
            if ((!reinterpret && extension.opcode != Opcode::Zext && extension.opcode != Opcode::Sext) ||
                extension.uses.size() != 1 || extension.defs.size() != 1 ||
                extension.patch || extension.defs[0].mode.bits > 64) continue;
            const auto source = extension.uses[0];
            if (source.kind != machine::RegisterKind::Virtual) continue;
            const auto found = definitions.find(source.id);
            if (found == definitions.end()) continue;
            auto& load = *found->second;
            if (load.patch) continue;
            // AND produces the same zero flag as TEST without a
            // SETcc and a widening move on the incoming path.
            const auto result = extension.defs.front();
            if (const auto input = truth_inputs.find(result.id);
                extension.opcode == Opcode::Zext && result.kind == machine::RegisterKind::Virtual &&
                input != truth_inputs.end() && uses[source.id] == 1 &&
                load.opcode == Opcode::TestNeImm && !load.has_side_effects &&
                load.uses.size() == 1 && load.uses.front().mode == result.mode) {
                noncanonical[result.id] = noncanonical[input->second] = true;
                load.opcode = Opcode::AndImm;
                load.defs = extension.defs;
                merged.insert(&extension);
                continue;
            }
            machine::Instruction* test = nullptr;
            if (uses[source.id] != 1) {
                if (reinterpret || uses[source.id] != 2 || load.has_side_effects ||
                    options_.optimize_for != OptimizationGoal::Speed ||
                    extension.defs[0].kind != machine::RegisterKind::Virtual ||
                    extension.defs[0].mode.bits <= source.mode.bits) continue;
                const auto branch = zero_tests.find(source.id);
                if (branch == zero_tests.end()) continue;
                test = branch->second;
            }
            if (reinterpret) {
                if ((source.mode.bits != 32 && source.mode.bits != 64) ||
                    result.mode != source.mode || result.kind != machine::RegisterKind::Virtual ||
                    current_.virtual_register_classes[result.id] != machine::VirtualRegisterClass::Integer ||
                    (load.opcode != Opcode::FpointerLoad && load.opcode != Opcode::FindexedLoad)) continue;
                // Read the same bytes at the original load, directly in
                // the result's register bank.
                load.opcode = load.opcode == Opcode::FpointerLoad ? Opcode::PointerLoad : Opcode::IndexedLoad;
                load.defs = extension.defs;
                merged.insert(&extension);
                continue;
            }
            // MOVSLQ and MOVL extend a dword to a qword.
            const bool dword = source.mode.bits == 32 &&
                extension.defs[0].mode.bits == 64;
            if (source.mode.bits != 8 && source.mode.bits != 16 && !dword) continue;
            const bool indexed = load.opcode == Opcode::IndexedLoad;
            const bool pointer = load.opcode == Opcode::PointerLoad;
            if (!indexed && !pointer && load.opcode != Opcode::Load &&
                load.opcode != Opcode::GlobalLoad) continue;
            if (indexed || pointer) {
                const machine::Operand zero{machine::ImmediateOperand{
                    0, 0, machine::i64, true}};
                const auto scale = indexed && load.operands.size() >= 3
                    ? load.operands[2] : machine::Operand{machine::ImmediateOperand{
                        indexed ? mode_bytes(source.mode) : 1, 0, machine::i64, true}};
                const auto scale_value = std::get<machine::ImmediateOperand>(scale).value;
                if (scale_value != 1 && scale_value != 2 &&
                    scale_value != 4 && scale_value != 8) continue;
                const auto displacement = indexed
                    ? (load.operands.size() >= 4 ? load.operands[3] : zero)
                    : (load.operands.size() >= 2 ? load.operands[1] : zero);
                load.operands = {zero, load.operands[0],
                    indexed ? load.operands[1] : zero, scale, displacement};
            }
            load.operands.push_back(machine::ImmediateOperand{
                source.mode.bits, 0, machine::i32, false});
            load.opcode = extension.opcode == Opcode::Zext
                ? Opcode::ZextLoad : Opcode::SextLoad;
            load.defs = extension.defs;
            // Both extensions preserve zero. Test the result of the
            // original memory access even when the cast was on one arm.
            if (test) {
                const auto wide = load.defs.front();
                test->uses.front() = wide;
                test->operands.front() = machine::RegisterOperand{wide};
                std::get<machine::ImmediateOperand>(test->opcode == Opcode::Select
                    ? test->operands[1] : test->operands.back()).mode = wide.mode;
            }
            merged.insert(&extension);
        }
    }
    for (auto& block : current_.blocks) {
        std::erase_if(block.instructions, [&](const machine::Instruction& value) {
            return merged.contains(&value);
        });
    }
    native::discard_debug_values(current_, noncanonical);
}

void MachineLowerer::fold_scalar_memory_operands() {
    if (!options_.fold_memory_operands) return;
    std::vector<unsigned> uses(current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
        }
    }
    for (auto& block : current_.blocks) {
        std::unordered_map<std::uint32_t, std::size_t> definitions;
        for (std::size_t index = 0;
             index < block.instructions.size(); ++index) {
            for (const auto& definition :
                 block.instructions[index].defs) {
                if (definition.kind ==
                    machine::RegisterKind::Virtual) {
                    definitions[definition.id] = index;
                }
            }
        }
        std::unordered_set<std::size_t> removed;
        for (std::size_t index = 0;
             index < block.instructions.size(); ++index) {
            auto& consumer = block.instructions[index];
            const bool branch = consumer.kind ==
                machine::InstructionKind::ConditionalBranch;
            const auto selected = branch ? consumer.condition_predicate : consumer.opcode;
            const auto base = binary_base_opcode(selected);
            const bool compare = has_property(base, OpcodeProperty::Comparison) &&
                !has_property(base, OpcodeProperty::Floating) &&
                !has_property(base, OpcodeProperty::Vector);
            const bool commutative =
                base == Opcode::Add || base == Opcode::Mul ||
                base == Opcode::And || base == Opcode::Or ||
                base == Opcode::Xor;
            // SUB reads memory only as its subtrahend.
            const bool subtract = base == Opcode::Sub && !branch;
            if ((!commutative && !compare && !subtract) || selected != base ||
                consumer.defs.size() != (branch ? 0U : 1U) ||
                consumer.uses.size() != 2 ||
                consumer.operands.size() != (branch ? 4U : 2U) ||
                consumer.uses.front().mode.bits > 64) {
                continue;
            }
            for (std::size_t memory_index = subtract ? 1 : 0;
                 memory_index < 2; ++memory_index) {

                const auto loaded = consumer.uses[memory_index];
                if (loaded.kind != machine::RegisterKind::Virtual ||
                    loaded.id >= uses.size() || uses[loaded.id] != 1) {
                    continue;
                }
                const auto found = definitions.find(loaded.id);
                if (found == definitions.end() ||
                    found->second >= index ||
                    removed.contains(found->second)) {
                    continue;
                }
                const auto& load = block.instructions[found->second];
                // A pointer load reads `displacement(base)`; the folded
                // form then has no index.
                const bool pointer = load.opcode == Opcode::PointerLoad &&
                    load.uses.size() == 1 && load.operands.size() <= 2;
                if ((!pointer &&
                     (load.opcode != Opcode::IndexedLoad ||
                      load.uses.size() != 2 || load.operands.size() < 2 ||
                      load.operands.size() > 4)) ||
                    load.defs.size() != 1 || load.patch ||
                    load.has_side_effects ||
                    load.defs.front().mode != loaded.mode) {
                    continue;
                }
                const auto* explicit_scale = load.operands.size() >= 3
                    ? std::get_if<machine::ImmediateOperand>(
                          &load.operands[2])
                    : nullptr;
                const auto scale = pointer ? std::uint64_t{1}
                    : explicit_scale
                    ? explicit_scale->value
                    : static_cast<std::uint64_t>(
                          mode_bytes(load.defs.front().mode));
                if (scale != 1 && scale != 2 && scale != 4 &&
                    scale != 8) {
                    continue;
                }
                const bool crosses_write = std::any_of(
                    block.instructions.begin() +
                        static_cast<std::ptrdiff_t>(found->second + 1),
                    block.instructions.begin() +
                        static_cast<std::ptrdiff_t>(index),
                    [](const machine::Instruction& between) {
                        return between.may_store ||
                               between.has_side_effects ||
                               between.kind ==
                                   machine::InstructionKind::Call;
                    });
                if (crosses_write) continue;

                const auto other = consumer.uses[1 - memory_index];
                auto predicate = selected;
                if (compare && memory_index == 0) {
                    switch (decode_opcode(selected)) {
                    case Opcode::CmpSlt: predicate = Opcode::CmpSgt; break;
                    case Opcode::CmpSle: predicate = Opcode::CmpSge; break;
                    case Opcode::CmpSgt: predicate = Opcode::CmpSlt; break;
                    case Opcode::CmpSge: predicate = Opcode::CmpSle; break;
                    case Opcode::CmpUlt: predicate = Opcode::CmpUgt; break;
                    case Opcode::CmpUle: predicate = Opcode::CmpUge; break;
                    case Opcode::CmpUgt: predicate = Opcode::CmpUlt; break;
                    case Opcode::CmpUge: predicate = Opcode::CmpUle; break;
                    default: break;
                    }
                }
                const auto truth = branch ? consumer.operands[1] : machine::Operand{};
                const auto falsity = branch ? consumer.operands[2] : machine::Operand{};
                if (branch) consumer.condition_predicate = memory_opcode(predicate);
                else consumer.opcode = memory_opcode(predicate);
                const machine::Operand zero{
                    machine::ImmediateOperand{0, 0, machine::i64, true}};
                if (pointer) {
                    consumer.uses = {other, load.uses[0]};
                    consumer.operands = {
                        machine::RegisterOperand{other}, load.operands[0],
                        zero, machine::ImmediateOperand{
                            1, 0, machine::i64, true},
                        load.operands.size() == 2 ? load.operands[1]
                                                  : zero};
                    consumer.clobbers.insert(consumer.clobbers.end(),
                                             load.clobbers.begin(),
                                             load.clobbers.end());
                } else {
                    consumer.uses = {other, load.uses[0], load.uses[1]};
                    consumer.operands = {
                        machine::RegisterOperand{other}, load.operands[0],
                        load.operands[1], machine::ImmediateOperand{
                            scale, 0, machine::i64, true},
                        load.operands.size() == 4 ? load.operands[3]
                                                  : zero};
                }
                if (branch) {
                    consumer.operands.insert(consumer.operands.begin() + 1,
                                             {truth, falsity});
                }
                if (compare) append_fixed_clobber(consumer, "rdx", machine::i64);
                consumer.may_load = true;
                removed.insert(found->second);
                break;
            }
        }
        if (removed.empty()) continue;
        std::vector<machine::Instruction> compact;
        compact.reserve(block.instructions.size() - removed.size());
        for (std::size_t index = 0;
             index < block.instructions.size(); ++index) {
            if (!removed.contains(index)) {
                compact.push_back(
                    std::move(block.instructions[index]));
            }
        }
        block.instructions = std::move(compact);
    }
}

void MachineLowerer::fold_float_memory_operands() {
    if (!options_.fold_memory_operands) return;
    std::vector<unsigned> uses(current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
        }
    }
    for (auto& block : current_.blocks) {
        std::unordered_map<std::uint32_t, std::size_t> definitions;
        for (std::size_t index = 0;
             index < block.instructions.size(); ++index) {
            for (const auto& definition :
                 block.instructions[index].defs) {
                if (definition.kind ==
                        machine::RegisterKind::Virtual) {
                    definitions[definition.id] = index;
                }
            }
        }
        std::unordered_set<std::size_t> removed;
        for (std::size_t index = 0;
             index < block.instructions.size(); ++index) {
            auto& consumer = block.instructions[index];
            const bool commutative =
                consumer.opcode == Opcode::Fadd ||
                consumer.opcode == Opcode::Fmul;
            const bool ordered = consumer.opcode == Opcode::Fsub ||
                consumer.opcode == Opcode::Fdiv;
            if ((!commutative && !ordered) ||
                consumer.defs.size() != 1 ||
                consumer.uses.size() != 2 ||
                consumer.uses.front().mode.bits > 64) {
                continue;
            }
            const auto first_memory_index = commutative
                ? std::size_t{0} : std::size_t{1};
            for (std::size_t memory_index = first_memory_index;
                 memory_index < 2; ++memory_index) {
                const auto loaded = consumer.uses[memory_index];
                if (loaded.kind != machine::RegisterKind::Virtual ||
                    loaded.id >= uses.size() || uses[loaded.id] != 1) {
                    continue;
                }
                const auto found = definitions.find(loaded.id);
                if (found == definitions.end() ||
                    found->second >= index ||
                    removed.contains(found->second)) {
                    continue;
                }
                const auto& load = block.instructions[found->second];
                const bool pointer = load.opcode == Opcode::FpointerLoad &&
                    load.uses.size() == 1 && load.operands.size() <= 2;
                if ((!pointer &&
                     (load.opcode != Opcode::FindexedLoad ||
                      load.uses.size() != 2 || load.operands.size() < 2 ||
                      load.operands.size() > 4)) ||
                    load.defs.size() != 1 || load.patch ||
                    load.has_side_effects) {
                    continue;
                }
                const machine::ImmediateOperand implicit_scale{
                    pointer ? 1U : mode_bytes(load.defs.front().mode), 0,
                    machine::i64, false};
                const auto* scale = !pointer && load.operands.size() >= 3
                    ? std::get_if<machine::ImmediateOperand>(
                          &load.operands[2])
                    : &implicit_scale;
                if (!scale || (scale->value != 1 &&
                               scale->value != 2 &&
                               scale->value != 4 &&
                               scale->value != 8)) {
                    continue;
                }
                const bool crosses_write = std::any_of(
                    block.instructions.begin() +
                        static_cast<std::ptrdiff_t>(
                            found->second + 1),
                    block.instructions.begin() +
                        static_cast<std::ptrdiff_t>(index),
                    [](const machine::Instruction& between) {
                        return between.may_store ||
                            between.has_side_effects ||
                            between.kind ==
                                machine::InstructionKind::Call;
                    });
                if (crosses_write) continue;
                const auto other = consumer.uses[1 - memory_index];
                consumer.opcode = memory_opcode(consumer.opcode);
                const machine::Operand zero{
                    machine::ImmediateOperand{0, 0, machine::i64, true}};
                if (pointer) {
                    consumer.uses = {other, load.uses[0]};
                    consumer.operands = {
                        machine::RegisterOperand{other}, load.operands[0],
                        zero, machine::Operand{*scale},
                        load.operands.size() == 2 ? load.operands[1]
                                                  : zero};
                    consumer.clobbers.insert(consumer.clobbers.end(),
                                             load.clobbers.begin(),
                                             load.clobbers.end());
                } else {
                    consumer.uses = {other, load.uses[0], load.uses[1]};
                    consumer.operands = {
                        machine::RegisterOperand{other}, load.operands[0],
                        load.operands[1], machine::Operand{*scale},
                        load.operands.size() == 4 ? load.operands[3]
                                                  : zero};
                }
                consumer.may_load = true;
                removed.insert(found->second);
                break;
            }
        }
        if (removed.empty()) continue;
        std::vector<machine::Instruction> compact;
        compact.reserve(block.instructions.size() - removed.size());
        for (std::size_t index = 0;
             index < block.instructions.size(); ++index) {
            if (!removed.contains(index)) {
                compact.push_back(
                    std::move(block.instructions[index]));
            }
        }
        block.instructions = std::move(compact);
    }
}

} // namespace cross::x86_64
