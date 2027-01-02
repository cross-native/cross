// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/function_cache.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "common/control_flow.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/lowering_jobs.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/operands.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

// The selected data base whose register reaches the object `symbol` names.
const DataBaseOptions* object_data_base(const hir::Module& module,
                                        const CompilerOptions& options,
                                        const machine::SymbolOperand& symbol) {
    if (symbol.is_function || !symbol.object || symbol.without_data_base) return nullptr;
    const auto& entity = module.object(*symbol.object);
    return entity.data_base ? &options.data_bases[*entity.data_base]
                            : nullptr;
}

bool MachineLowerer::fold_pointer_offsets(machine::Function& function) {
    if (!options_.combine_addresses && !naked_) return false;
    bool changed = false;
    std::vector<machine::ImmediateOperand*> constants(function.virtual_registers.size());
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.opcode != Opcode::Constant ||
                instruction.defs.size() != 1 ||
                instruction.defs.front().kind !=
                    machine::RegisterKind::Virtual ||
                instruction.operands.empty()) {
                continue;
            }
            auto* immediate =
                std::get_if<machine::ImmediateOperand>(
                    &instruction.operands.front());
            if (immediate && instruction.defs.front().id <
                                 constants.size()) {
                constants[instruction.defs.front().id] = immediate;
            }
        }
    }

    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            const auto opcode = decode_opcode(instruction.opcode);
            const bool indexed_address =
                opcode == Opcode::IndexedAddress;
            const bool indexed_load =
                opcode == Opcode::IndexedLoadSigned ||
                opcode == Opcode::IndexedLoadUnsigned ||
                opcode == Opcode::FindexedLoad;
            if ((!indexed_address && !indexed_load) ||
                instruction.uses.size() != 2 ||
                instruction.operands.empty()) {
                continue;
            }
            const auto index = instruction.uses[1];
            if (index.kind != machine::RegisterKind::Virtual ||
                index.id >= constants.size() || !constants[index.id]) {
                continue;
            }
            const auto* scale =
                std::get_if<machine::ImmediateOperand>(
                    &instruction.operands.back());
            // An address index wraps with the address, so a constant
            // index is a signed element count of its width.
            const auto& constant = *constants[index.id];
            const auto width = std::min<unsigned>(constant.mode.bits, 64U);
            if (!scale || width == 0 || scale->value > 0x8000U ||
                (width == 64 ? constant.high != 0 &&
                                   constant.high != ~std::uint64_t{0}
                             : constant.high != 0)) {
                continue;
            }
            const auto shift = 64U - width;
            const auto elements = static_cast<std::int64_t>(
                constant.value << shift) >> shift;
            if (elements < std::numeric_limits<std::int16_t>::min() ||
                elements > std::numeric_limits<std::int16_t>::max()) {
                continue;
            }
            const auto signed_bytes =
                elements * static_cast<std::int64_t>(scale->value);
            if (signed_bytes < std::numeric_limits<std::int16_t>::min() ||
                signed_bytes > std::numeric_limits<std::int16_t>::max()) {
                continue;
            }
            const auto bytes = static_cast<std::uint64_t>(signed_bytes);
            const auto base = instruction.uses.front();
            if (indexed_address) {
                instruction.opcode = Opcode::PointerOffset;
            } else if (opcode == Opcode::IndexedLoadSigned) {
                instruction.opcode = Opcode::PointerLoadSigned;
            } else if (opcode == Opcode::IndexedLoadUnsigned) {
                instruction.opcode = Opcode::PointerLoadUnsigned;
            } else {
                instruction.opcode = Opcode::FpointerLoad;
            }
            instruction.uses = {base};
            instruction.operands = {
                machine::RegisterOperand{base},
                machine::ImmediateOperand{
                    bytes, 0,
                    {static_cast<std::uint16_t>(hir_.address_bits)},
                    true}};
            changed = true;
        }
    }

    changed = share_index_scales(function) || changed;
    changed = displace_indexed_offsets(function) || changed;

    constants.assign(function.virtual_registers.size(), nullptr);
    std::vector<const machine::Instruction*> definitions(
        function.virtual_registers.size());
    // Keep an address already available across a call or CFG edge
    // instead of extending the original base across that boundary.
    std::vector<unsigned> readers(function.virtual_registers.size());
    std::vector<unsigned> definition_depths(
        function.virtual_registers.size());
    std::vector<unsigned> definition_regions(definitions.size());
    const auto depths = native::loop_depths(function);
    unsigned region = 0;
    for (auto& block : function.blocks) {
        ++region;
        for (auto& instruction : block.instructions) {
            if (instruction.opcode == Opcode::Constant && instruction.defs.size() == 1 &&
                instruction.defs.front().kind == machine::RegisterKind::Virtual &&
                !instruction.operands.empty())
                constants[instruction.defs.front().id] =
                    std::get_if<machine::ImmediateOperand>(&instruction.operands.front());
            if (instruction.kind == machine::InstructionKind::Call)
                ++region;
            for (const auto definition : instruction.defs) {
                if (definition.kind ==
                        machine::RegisterKind::Virtual &&
                    definition.id < definitions.size()) {
                    definitions[definition.id] = &instruction;
                    definition_regions[definition.id] = region;
                    definition_depths[definition.id] =
                        block.id.value < depths.size()
                            ? depths[block.id.value] : 0U;
                }
            }
            for (std::size_t index = 0; index < instruction.uses.size();
                 ++index) {
                const auto use = instruction.uses[index];
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < readers.size() &&
                    std::find(instruction.uses.begin(),
                              instruction.uses.begin() +
                                  static_cast<std::ptrdiff_t>(index),
                              use) == instruction.uses.begin() +
                                          static_cast<std::ptrdiff_t>(index)) {
                    ++readers[use.id];
                }
            }
        }
    }
    // A store can block a later copy's load from supplying its
    // predecessor's load-to-store gap. Check every load in the chain
    // against the stores of the copies before it.
    struct Copy {
        const machine::Instruction* load;
        const machine::Instruction* store;
    };
    std::vector<std::vector<Copy>> copies(region + 1);
    if (options_.schedule_insns && options_.optimize_for == OptimizationGoal::Speed) {
        region = 0;
        for (const auto& block : function.blocks) {
            ++region;
            for (const auto& instruction : block.instructions) {
                if (instruction.kind == machine::InstructionKind::Call)
                    ++region;
                if (!register_store(instruction)) continue;
                const auto data = instruction.uses.back();
                if (data.kind != machine::RegisterKind::Virtual ||
                    definition_regions[data.id] != region) continue;
                const auto* load = definitions[data.id];
                if (load->may_load && load_gap(subtarget_, *load, &function))
                    copies[region].push_back({load, &instruction});
            }
        }
    }
    const auto overlaps = [](const machine::Instruction& load,
                             const machine::Instruction& store) {
        return !load.memory || !store.memory || mir::may_alias(*load.memory, *store.memory);
    };
    std::vector<bool> ordered_copies(copies.size());
    for (std::size_t i = 0; i < copies.size(); ++i) {
        const auto& chain = copies[i];
        if (chain.size() < 2) continue;
        const bool blocked = std::ranges::any_of(chain, [&](const Copy& load_copy) {
            return std::ranges::any_of(chain, [&](const Copy& store_copy) {
                const auto& load = *load_copy.load;
                const auto& store = *store_copy.store;
                return &store < &load && (!load.memory || !store.memory ||
                    mir::may_read_written(*store.memory, *load.memory));
            });
        });
        if (!blocked) continue;
        // The scheduler orders stores. Once a store must follow the
        // load, it and all subsequent stores before the reader cover
        // the gap even when none of the address adds survive. So do
        // the other loads of a group that must precede the reader.
        ordered_copies[i] = !std::ranges::all_of(chain, [&](const Copy& copy) {
            if (copy.load >= copy.store) return false;
            const auto first = std::find_if(copy.load + 1, copy.store,
                [&](const machine::Instruction& store) {
                    return register_store(store) && overlaps(*copy.load, store);
                });
            const auto stores = std::count_if(first, copy.store, register_store);
            const auto loads = std::count_if(copy.load + 1, copy.store,
                [&](const machine::Instruction& load) {
                    return load.may_load && !load.may_store && overlaps(load, *copy.store);
                });
            return stores + loads >= load_gap(subtarget_, *copy.load, &function);
        });
    }

    const auto& entity = hir_.function(function.source);
    const bool exact_clobbers = private_clobbers(entity) &&
        (inputs_ ? inputs_->called : group_ && group_->called.contains(entity.id.value));
    struct ConstantAccess {
        machine::Instruction* instruction;
        std::uint64_t high;
        std::int16_t low;
    };
    std::unordered_map<std::uint32_t, std::vector<ConstantAccess>> accesses;
    const auto live = native::virtual_liveness(function, phi_instruction);
    region = 0;
    for (auto& block : function.blocks) {
        // The backward walk observes the original uses of each
        // instruction before rewriting it.
        region += 1 + static_cast<unsigned>(std::ranges::count(
            block.instructions, machine::InstructionKind::Call,
            &machine::Instruction::kind));
        unsigned access_region = region;
        const auto& block_live = live.blocks[live.index(block.id)];
        native::walk_liveness(block, block_live,
            [](machine::Register reg) -> std::optional<std::size_t> {
                if (reg.kind == machine::RegisterKind::Virtual) return reg.id;
                return std::nullopt;
            }, phi_instruction, [&](std::size_t i, const auto& before, const auto&) {
            auto& instruction = block.instructions[i];
            if (instruction.kind == machine::InstructionKind::Call)
                --access_region;
            const auto opcode = decode_opcode(instruction.opcode);
            if (opcode == Opcode::Machine) {
                changed = fold_form_displacements(instruction,
                                                  definitions) ||
                          changed;
                return;
            }
            const bool unaligned_access =
                opcode == Opcode::UnalignedLoadSigned ||
                opcode == Opcode::UnalignedLoadUnsigned ||
                opcode == Opcode::UnalignedStore;
            const bool pointer_access =
                opcode == Opcode::PointerLoadSigned ||
                opcode == Opcode::PointerLoadUnsigned ||
                opcode == Opcode::FpointerLoad ||
                opcode == Opcode::PointerStore ||
                opcode == Opcode::FpointerStore || unaligned_access;
            if (!pointer_access || instruction.uses.empty() ||
                instruction.operands.size() < instruction.uses.size())
                return;
            const auto* field = instruction.operands.size() == instruction.uses.size() + 1
                ? std::get_if<machine::ImmediateOperand>(&instruction.operands.back())
                : nullptr;
            if (!field && instruction.operands.size() != instruction.uses.size())
                return;

            const bool store = instruction.may_store && instruction.defs.empty();
            const auto data = store ? instruction.uses.back() : instruction.defs.front();
            if (unaligned_access && data.mode.bits > 64) return;
            const auto tail = unaligned_access ? (data.mode.bits + 7) / 8 - 1 :
                data.mode.bits == 64 &&
                (opcode == Opcode::FpointerLoad || opcode == Opcode::FpointerStore) &&
                (!subtarget_.has_feature(Feature::Mips2) ||
                 (subtarget_.has_feature(Feature::Fp32) &&
                  !subtarget_.has_instruction(store ? Instruction::Sdc1 : Instruction::Ldc1)))
                    ? 4 : 0;

            const auto address = instruction.uses.front();
            auto base = address;
            auto replacement = address;
            auto bytes = field ? field->value : 0;
            std::uint64_t displacement = 0;
            while (base.kind == machine::RegisterKind::Virtual &&
                   base.id < definitions.size() && definitions[base.id] &&
                   definitions[base.id]->opcode == Opcode::PointerOffset &&
                   definitions[base.id]->uses.size() == 1 &&
                   definitions[base.id]->operands.size() == 2) {
                const auto& offset = *definitions[base.id];
                const auto source = offset.uses.front();
                // An incoming base can replace a shared address if
                // it is already live here. In callees with exact
                // clobber summaries require it to live out, too: a
                // temporary ending here can change the caller's colors.
                if (base != address && readers[base.id] > 1 &&
                    definition_depths[base.id] == 0 &&
                    (ordered_copies[access_region] ||
                     source.kind != machine::RegisterKind::Virtual ||
                     ((definition_regions[base.id] != access_region ||
                       definition_regions[source.id] != access_region) &&
                      (!before.contains(source.id) ||
                       (exact_clobbers && !block_live.out.contains(source.id)))))) break;
                const auto* immediate =
                    std::get_if<machine::ImmediateOperand>(&offset.operands.back());
                if (!immediate) break;
                bytes += immediate->value;
                base = source;
                if (const auto sum = static_cast<std::int64_t>(bytes);
                    std::in_range<std::int16_t>(sum) &&
                    std::in_range<std::int16_t>(sum + tail)) {
                    replacement = base;
                    displacement = bytes;
                }
            }
            // Collect every access before changing a shared constant.
            // The base must not also supply the stored data.
            if (address.kind == machine::RegisterKind::Virtual && constants[address.id] &&
                std::ranges::count(instruction.uses, address) == 1) {
                const auto sum = constants[address.id]->value + bytes;
                const auto low = static_cast<std::int16_t>(sum);
                // LUI sign-extends even for 32-bit pointers on MIPS III.
                // Adding -16 to that base must not turn 0x7ffffff0
                // into 0xffffffff7ffffff0 in the address adder.
                const auto pointer = address.mode.bits == 32
                    ? static_cast<std::uint64_t>(static_cast<std::int32_t>(sum)) : sum;
                const auto high = pointer - static_cast<std::uint64_t>(low);
                const bool vector = data.mode.bits == 128 && subtarget_.has_feature(Feature::Rsp);
                if (high && std::in_range<std::int16_t>(low + tail) &&
                    std::in_range<std::int32_t>(static_cast<std::int64_t>(high))) {
                    const auto bits = address.mode.bits == 32 ? static_cast<std::uint32_t>(high) : high;
                    accesses[address.id].push_back({&instruction, bits, low});
                } else if (!high && std::in_range<std::int16_t>(low + tail) &&
                           (!vector || rsp_vector_reach(low, instruction.may_be_unaligned))) {
                    replacement = machine::Register::physical_register({0}, address.mode);
                    displacement = static_cast<std::uint64_t>(std::int64_t{low});
                }
            }
            if (replacement == address) return;
            instruction.uses.front() = replacement;
            instruction.operands.front() = register_operand(replacement);
            const auto immediate = immediate_operand(displacement, 0, address.mode, true);
            if (field) instruction.operands.back() = immediate;
            else instruction.operands.push_back(immediate);
            changed = true;
        });
    }
    for (const auto& [id, uses] : accesses) {
        if (uses.size() != readers[id]) continue;
        const auto high = uses.front().high;
        auto& constant = *constants[id];
        if (constant.value == high ||
            !std::ranges::all_of(uses, [&](auto access) { return access.high == high; })) continue;
        constant.value = high;
        for (auto [op, base, low] : uses) {
            const auto field = immediate_operand(static_cast<std::uint64_t>(low), 0, constant.mode, true);
            if (op->operands.size() == op->uses.size()) op->operands.push_back(field);
            else op->operands.back() = field;
        }
        changed = true;
    }
    return changed;
}

// A local passed once and otherwise accessed through constant
// displacements needs its address in a register only at that call.
// Count uses after dead address calculations have been removed. An
// address still needed by other calls or indexing may already be in
// a register, and its pointer stores can fill branch delay slots.
bool MachineLowerer::fold_frame_accesses(machine::Function& function) const {
    if (!options_.combine_addresses || naked_) return false;
    struct Base {
        std::optional<machine::StackSlotOperand> slot;
        unsigned register_uses{};
        bool passed{};
    };
    std::vector<Base> bases(function.virtual_registers.size());
    machine::for_each_instruction(function, [&](const machine::Instruction& value) {
        if (value.opcode == Opcode::StackAddress)
            bases[value.defs.front().id].slot =
                std::get<machine::StackSlotOperand>(value.operands.front());
        const bool access = displacement_access(value, subtarget_);
        const bool argument = value.kind == machine::InstructionKind::Call ||
            (value.kind == machine::InstructionKind::Copy && value.defs.size() == 1 &&
             value.defs.front().kind == machine::RegisterKind::Physical);
        for (std::size_t i = access ? 1 : 0; i < value.uses.size(); ++i) {
            const auto use = value.uses[i];
            if (use.kind != machine::RegisterKind::Virtual) continue;
            ++bases[use.id].register_uses;
            bases[use.id].passed |= argument;
        }
    });
    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& value : block.instructions) {
            if (!displacement_access(value, subtarget_)) continue;
            const auto address = value.uses.front();
            if (address.kind != machine::RegisterKind::Virtual) continue;
            const auto& base = bases[address.id];
            if (!base.slot || !base.passed || base.register_uses != 1) continue;
            auto slot = *base.slot;
            const bool store = value.may_store;
            slot.mode = store ? value.uses.back().mode : value.defs.front().mode;
            const auto* displacement = std::get_if<machine::ImmediateOperand>(
                &value.operands.back());
            const auto offset = slot.offset +
                (displacement ? static_cast<std::int64_t>(displacement->value) : 0);
            if (offset < 0 || static_cast<std::uint64_t>(offset) +
                    (slot.mode.bits + 7U) / 8U > function.stack_slots[slot.slot.value].size)
                continue;
            slot.offset = static_cast<std::int32_t>(offset);
            changed = select_frame_access(value, slot) || changed;
        }
    }
    return changed;
}

// An access through an indexed address that nothing else reads, whose
// base adds constant offsets, adds the index to what the offsets add to
// and takes their sum as its displacement, under the same conditions as
// the offsets that fold_pointer_offsets folds directly.
bool MachineLowerer::displace_indexed_offsets(machine::Function& function) {
    const auto count = function.virtual_registers.size();
    std::vector<machine::Instruction*> definitions(count);
    std::vector<unsigned> readers(count);
    std::vector<unsigned> definition_depths(count);
    const auto depths = native::loop_depths(function);
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            for (const auto definition : instruction.defs) {
                if (definition.kind == machine::RegisterKind::Virtual &&
                    definition.id < count) {
                    definitions[definition.id] = &instruction;
                    definition_depths[definition.id] =
                        block.id.value < depths.size()
                            ? depths[block.id.value] : 0U;
                }
            }
            for (std::size_t index = 0; index < instruction.uses.size();
                 ++index) {
                const auto use = instruction.uses[index];
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < count &&
                    std::find(instruction.uses.begin(),
                              instruction.uses.begin() +
                                  static_cast<std::ptrdiff_t>(index),
                              use) == instruction.uses.begin() +
                                          static_cast<std::ptrdiff_t>(index)) {
                    ++readers[use.id];
                }
            }
        }
    }
    const auto defined_by = [&](machine::Register value, Opcode opcode)
        -> machine::Instruction* {
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= count || !definitions[value.id] ||
            decode_opcode(definitions[value.id]->opcode) != opcode) {
            return nullptr;
        }
        return definitions[value.id];
    };
    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            const auto opcode = decode_opcode(instruction.opcode);
            const bool store = opcode == Opcode::PointerStore ||
                opcode == Opcode::FpointerStore;
            if ((!store && opcode != Opcode::PointerLoadSigned &&
                 opcode != Opcode::PointerLoadUnsigned &&
                 opcode != Opcode::FpointerLoad) ||
                instruction.uses.empty() ||
                instruction.operands.size() != (store ? 2U : 1U)) {
                continue;
            }
            const auto address = instruction.uses.front();
            auto* indexed = defined_by(address, Opcode::IndexedAddress);
            if (!indexed || readers[address.id] != 1 ||
                std::count(instruction.uses.begin(),
                           instruction.uses.end(), address) != 1 ||
                indexed->uses.size() != 2 ||
                indexed->operands.size() != 3) {
                continue;
            }
            auto base = indexed->uses.front();
            std::optional<machine::ImmediateOperand> displacement;
            while (const auto* offset =
                       defined_by(base, Opcode::PointerOffset)) {
                const auto* constant = offset->operands.size() == 2
                    ? std::get_if<machine::ImmediateOperand>(
                          &offset->operands.back())
                    : nullptr;
                if (!constant || offset->uses.size() != 1 ||
                    (readers[base.id] > 1 &&
                     definition_depths[base.id] == 0)) {
                    break;
                }
                const auto sum =
                    (displacement ? static_cast<std::int64_t>(
                                        displacement->value)
                                  : 0) +
                    static_cast<std::int64_t>(constant->value);
                if (sum < std::numeric_limits<std::int16_t>::min() ||
                    sum > std::numeric_limits<std::int16_t>::max() - 7) {
                    break;
                }
                displacement = *constant;
                displacement->value = static_cast<std::uint64_t>(sum);
                base = offset->uses.front();
            }
            if (!displacement) continue;
            const auto result = create_integer_temporary(
                function, address.mode, indexed->location, "indexed");
            indexed->defs = {result};
            indexed->uses.front() = base;
            indexed->operands.front() = machine::RegisterOperand{base};
            instruction.uses.front() = result;
            instruction.operands.front() = machine::RegisterOperand{result};
            instruction.operands.push_back(*displacement);
            changed = true;
        }
    }
    return changed;
}

// Folds a constant pointer offset into a registry form's memory
// displacement while the sum stays within the form's field. A constant
// address is an offset from $zero.
bool MachineLowerer::fold_form_displacements(
    machine::Instruction& instruction,
    const std::vector<const machine::Instruction*>& definitions) const {
    const auto& form = subtarget_.target().instructions.at(
        std::get<machine::ImmediateOperand>(instruction.operands.front())
            .value);
    bool changed = false;
    std::size_t next = 1;
    for (const auto& field : form.operands) {
        if (!field.allow_memory) {
            // A register that the form reads and writes takes two.
            next += field.allow_register &&
                    field.role == InstructionOperandRole::InOut ? 2 : 1;
            continue;
        }
        auto& base = std::get<machine::RegisterOperand>(
            instruction.operands[next]);
        auto& displacement = std::get<machine::ImmediateOperand>(
            instruction.operands[next + 1]);
        next += 2;
        const auto address = base.value;
        if (address.kind != machine::RegisterKind::Virtual ||
            address.id >= definitions.size() ||
            !definitions[address.id]) {
            continue;
        }
        const auto& definition = *definitions[address.id];
        const bool fixed = definition.opcode == Opcode::Constant;
        if (!fixed && (definition.opcode != Opcode::PointerOffset || definition.uses.size() != 1)) continue;
        const auto* offset = std::get_if<machine::ImmediateOperand>(&definition.operands.back());
        if (!offset) continue;
        const auto sum = static_cast<std::int64_t>(displacement.value) +
                         static_cast<std::int64_t>(offset->value);
        const auto scale = form.feature == "rsp" ? rsp_scale(form.assembly_mnemonic) : 1;
        // The transfers of a register group have a displacement each.
        if (field.register_class == "floating" ? sum != 0
            : sum % scale || sum / scale < field.memory_offset_minimum ||
              sum / scale > field.memory_offset_maximum) {
            continue;
        }
        const auto replacement = fixed ? machine::Register::physical_register({0}, address.mode)
                                       : definition.uses.front();
        const auto use = std::find(instruction.uses.begin(),
                                   instruction.uses.end(), address);
        if (use == instruction.uses.end()) continue;
        *use = replacement;
        base.value = replacement;
        displacement.value = static_cast<std::uint64_t>(sum);
        changed = true;
    }
    return changed;
}

machine::Register MachineLowerer::create_integer_temporary(
    machine::Function& function, machine::IntegerMode mode,
    SourceLocation location, std::string_view purpose) {
    const machine::VirtualRegisterId id{
        static_cast<std::uint32_t>(function.virtual_registers.size())};
    function.virtual_registers.push_back(mode);
    function.virtual_register_classes.push_back(
        machine::VirtualRegisterClass::Integer);
    function.virtual_register_assignments.push_back(std::nullopt);
    function.rematerialized_immediates.push_back(std::nullopt);

    machine::StackSlot spill;
    spill.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
    spill.kind = machine::StackSlotKind::Spill;
    spill.size = mode.bits > 64 ? 16U : mode.bits > 32 ? 8U : 4U;
    spill.alignment = spill.size;
    spill.location = location;
    spill.name = "$" + std::string(purpose) + "." +
                 std::to_string(id.value);
    spill.spill_for = id;
    function.stack_slots.push_back(std::move(spill));
    return machine::Register::virtual_register(id, mode);
}

machine::Register MachineLowerer::create_floating_temporary(
    machine::Function& function, SourceLocation location,
    std::string_view purpose, machine::IntegerMode mode) {
    const auto value = create_integer_temporary(function, mode, location, purpose);
    function.virtual_register_classes[value.id] =
        machine::VirtualRegisterClass::Floating;
    return value;
}

// Indexed operations of a block that scale one index by one power of
// two share one shift once `minimum_uses` of them do; a shared or lone
// shift is a separate operation that scheduling and delay slots place
// on its own, and the operations add the shifted index unscaled.
bool MachineLowerer::share_index_scales(machine::Function& function,
                        unsigned minimum_uses) {
    struct Group {
        machine::Register index;
        std::uint64_t scale{};
        std::size_t first{};
        unsigned uses{};
        std::optional<machine::Register> scaled;
    };
    const auto scale_of = [&](const machine::Instruction& instruction)
        -> std::optional<std::pair<machine::Register, std::uint64_t>> {
        const auto opcode = decode_opcode(instruction.opcode);
        if (opcode != Opcode::IndexedAddress &&
            opcode != Opcode::IndexedLoadSigned &&
            opcode != Opcode::IndexedLoadUnsigned &&
            opcode != Opcode::FindexedLoad) {
            return std::nullopt;
        }
        if (instruction.uses.size() != 2 ||
            instruction.operands.size() < 3) {
            return std::nullopt;
        }
        const auto index = instruction.uses[1];
        const auto* scale = std::get_if<machine::ImmediateOperand>(
            &instruction.operands.back());
        if (index.kind != machine::RegisterKind::Virtual || !scale ||
            scale->value <= 1 || !std::has_single_bit(scale->value) ||
            index.mode.bits != hir_.address_bits) {
            return std::nullopt;
        }
        if (release6(subtarget_) && scale->value <= 16 &&
            (hir_.address_bits == 32 || subtarget_.has_feature(Feature::Mips64r6)))
            return std::nullopt;
        return std::pair{index, scale->value};
    };

    bool changed = false;
    for (auto& block : function.blocks) {
        std::vector<Group> groups;
        for (std::size_t position = 0;
             position < block.instructions.size(); ++position) {
            const auto candidate = scale_of(block.instructions[position]);
            if (!candidate) continue;
            const auto found = std::find_if(
                groups.begin(), groups.end(), [&](const Group& group) {
                    return group.index == candidate->first &&
                           group.scale == candidate->second;
                });
            if (found == groups.end()) {
                groups.push_back(
                    {candidate->first, candidate->second, position, 1,
                     std::nullopt});
            } else {
                ++found->uses;
            }
        }
        std::erase_if(groups, [&](const Group& group) {
            return group.uses < minimum_uses;
        });
        if (groups.empty()) continue;

        for (auto& group : groups) {
            group.scaled = create_integer_temporary(
                function, group.index.mode,
                block.instructions[group.first].location,
                "index.scale");
        }

        std::vector<machine::Instruction> rewritten;
        rewritten.reserve(block.instructions.size() + groups.size());
        for (std::size_t position = 0;
             position < block.instructions.size(); ++position) {
            for (const auto& group : groups) {
                if (group.first != position) continue;
                machine::Instruction shift;
                shift.kind = machine::InstructionKind::Target;
                shift.opcode = Opcode::Shl;
                // A scale shared by addresses can run before the
                // update that precedes the first memory access.
                const auto& address = block.instructions[position];
                shift.inline_site = address.inline_site;
                if (shift.inline_site || address.location.inline_origin) shift.location = address.location;
                shift.take_debug_place(address);
                shift.operands = {
                    machine::RegisterOperand{group.index},
                    machine::ImmediateOperand{
                        static_cast<std::uint64_t>(
                            std::countr_zero(group.scale)), 0,
                        group.index.mode, false}};
                shift.uses = {group.index};
                shift.defs = {*group.scaled};
                rewritten.push_back(std::move(shift));
            }

            auto instruction = std::move(block.instructions[position]);
            const auto candidate = scale_of(instruction);
            if (candidate) {
                const auto group = std::find_if(
                    groups.begin(), groups.end(), [&](const Group& value) {
                        return value.index == candidate->first &&
                               value.scale == candidate->second;
                    });
                if (group != groups.end()) {
                    instruction.uses[1] = *group->scaled;
                    instruction.operands[1] =
                        machine::RegisterOperand{*group->scaled};
                    std::get<machine::ImmediateOperand>(
                        instruction.operands.back()).value = 1;
                }
            }
            rewritten.push_back(std::move(instruction));
        }
        block.instructions = std::move(rewritten);
        changed = true;
    }
    return changed;
}

machine::SymbolOperand MachineLowerer::object_symbol(hir::ObjectId id) const {
    machine::SymbolOperand symbol{hir_.object(id).link_symbol, 0, false, id};
    symbol.without_data_base = binds_data_base_;
    return symbol;
}

// Whether a selected data base holds its base in `physical`.
bool MachineLowerer::data_base_register(machine::PhysicalRegisterId physical) const {
    return std::any_of(options_.data_bases.begin(),
                       options_.data_bases.end(),
                       [&](const DataBaseOptions& base) {
                           return gpr_id(base.base) == physical;
                       });
}

// An access through the address of an object that a data base reaches
// becomes a global access, one instruction off the base register.
bool MachineLowerer::fold_data_base_addresses(machine::Function& function) {
    std::unordered_map<std::uint32_t, machine::SymbolOperand> addresses;
    for (const auto& block : function.blocks) {
        for (const auto& value : block.instructions) {
            const auto* symbol =
                decode_opcode(value.opcode) == Opcode::GlobalAddress &&
                        value.defs.size() == 1 &&
                        value.defs.front().kind ==
                            machine::RegisterKind::Virtual
                    ? std::get_if<machine::SymbolOperand>(
                          &value.operands.front())
                    : nullptr;
            if (symbol && object_data_base(hir_, options_, *symbol)) {
                addresses.emplace(value.defs.front().id, *symbol);
            }
        }
    }
    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& value : block.instructions) {
            const auto opcode = decode_opcode(value.opcode);
            const bool store = opcode == Opcode::PointerStore ||
                               opcode == Opcode::FpointerStore;
            if ((!store && opcode != Opcode::PointerLoadSigned &&
                 opcode != Opcode::PointerLoadUnsigned &&
                 opcode != Opcode::FpointerLoad) ||
                value.uses.empty() || !value.live_across_call.empty() ||
                value.uses.front().kind !=
                    machine::RegisterKind::Virtual ||
                (store && (value.uses.size() != 2 ||
                           value.uses[1] == value.uses[0]))) {
                continue;
            }
            // The access adds no displacement or an immediate one.
            const auto found = addresses.find(value.uses.front().id);
            const auto* offset =
                value.operands.size() == (store ? 3U : 2U)
                    ? std::get_if<machine::ImmediateOperand>(
                          &value.operands.back())
                    : nullptr;
            if (found == addresses.end() ||
                (!offset && value.operands.size() != (store ? 2U : 1U))) {
                continue;
            }
            // Word pairs and MIPS I doubleword FPR halves keep their
            // address register.
            const auto bits = store ? value.uses.back().mode.bits
                                    : value.defs.front().mode.bits;
            if (bits > 32 &&
                !subtarget_.has_feature(
                    opcode == Opcode::FpointerLoad ||
                            opcode == Opcode::FpointerStore
                        ? Feature::Mips2 : Feature::Mips3)) {
                continue;
            }
            auto symbol = found->second;
            if (offset) {
                symbol.addend += static_cast<std::int64_t>(offset->value);
            }
            if (store) {
                const auto source = value.uses.back();
                value.opcode = opcode == Opcode::PointerStore
                    ? Opcode::GlobalStore : Opcode::FglobalStore;
                value.operands = {symbol, register_operand(source)};
                value.uses = {source};
            } else {
                value.opcode = opcode == Opcode::PointerLoadSigned
                    ? Opcode::GlobalLoadSigned
                    : opcode == Opcode::PointerLoadUnsigned
                          ? Opcode::GlobalLoadUnsigned
                          : Opcode::FglobalLoad;
                value.operands = {symbol};
                value.uses.clear();
            }
            changed = true;
        }
    }
    return changed;
}

// Where %lo alone is an address, a scalar access adds it to $zero or to
// an index instead of reading a register for the object. So does a whole
// vector whose object a data base keeps within its shorter reach. An
// index adds to a constant address in the same way.
bool MachineLowerer::fold_low_addresses(machine::Function& function) const {
    using Instruction = machine::Instruction;
    const auto virtual_register = [](machine::Register reg) { return reg.kind == machine::RegisterKind::Virtual; };
    std::vector<const Instruction*> definitions(function.virtual_registers.size());
    std::vector<std::vector<Instruction*>> readers(definitions.size());
    for (auto& block : function.blocks) for (auto& value : block.instructions) {
        for (const auto reg : value.defs)
            if (virtual_register(reg)) definitions[reg.id] = &value;
        for (const auto* inputs : {&value.uses, &value.live_across_call})
            for (const auto reg : *inputs)
                if (virtual_register(reg)) readers[reg.id].push_back(&value);
    }
    const auto zero = machine::Register::physical_register({0}, {static_cast<std::uint16_t>(hir_.address_bits)});
    const auto pointer_access = [](Opcode opcode) {
        switch (opcode) {
        case Opcode::GlobalLoadSigned: return Opcode::PointerLoadSigned;
        case Opcode::GlobalLoadUnsigned: return Opcode::PointerLoadUnsigned;
        case Opcode::GlobalStore: return Opcode::PointerStore;
        case Opcode::FglobalLoad: return Opcode::FpointerLoad;
        case Opcode::FglobalStore: return Opcode::FpointerStore;
        default: return opcode;
        }
    };
    // Gives the access its base and the object's or constant address as
    // the displacement, which takes up the one so far.
    const auto fold = [&](Instruction& value, machine::Register base, machine::Operand low) {
        const auto opcode = decode_opcode(value.opcode);
        const bool vector = opcode == Opcode::FpointerLoad || opcode == Opcode::FpointerStore;
        if (!vector && opcode != Opcode::PointerLoadSigned && opcode != Opcode::PointerLoadUnsigned &&
            opcode != Opcode::PointerStore) return false;
        const bool displaced = value.operands.size() > value.uses.size();
        const auto* displacement = displaced ? std::get_if<machine::ImmediateOperand>(&value.operands.back()) : nullptr;
        if (displaced && !displacement) return false;
        auto offset = displaced ? static_cast<std::int64_t>(displacement->value) : 0;
        if (auto* symbol = std::get_if<machine::SymbolOperand>(&low)) {
            const auto* data = object_data_base(hir_, options_, *symbol);
            if (vector && (!data || data->base != "zero")) return false;
            offset = symbol->addend += offset;
        } else {
            offset += static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(low).value);
            if (!std::in_range<std::int16_t>(offset)) return false;
            low = immediate_operand(static_cast<std::uint64_t>(offset), 0, zero.mode, true);
        }
        if (vector && (value.may_be_unaligned || !rsp_vector_reach(offset, false))) return false;
        if (displaced) value.operands.pop_back();
        value.operands.emplace_back(std::move(low));
        value.operands.front() = register_operand(base);
        value.uses.front() = base;
        return true;
    };
    bool changed = false;
    for (auto& block : function.blocks) for (auto& value : block.instructions) {
        if (const auto opcode = pointer_access(decode_opcode(value.opcode)); opcode != value.opcode) {
            const auto symbol = std::get<machine::SymbolOperand>(value.operands.front());
            auto access = value;
            access.opcode = opcode;
            access.operands.front() = register_operand(zero);
            access.uses.insert(access.uses.begin(), zero);
            if (absolute_unreachable(symbol) || !fold(access, zero, symbol)) continue;
            value = std::move(access);
            changed = true;
            continue;
        }
        const auto* address = !value.uses.empty() && virtual_register(value.uses.front())
            ? definitions[value.uses.front().id] : nullptr;
        if (!address || (address->opcode != Opcode::GlobalAddress && address->opcode != Opcode::Constant)) continue;
        const auto& low = address->operands.front();
        const auto* symbol = std::get_if<machine::SymbolOperand>(&low);
        if (symbol && (!symbol->object || absolute_unreachable(*symbol))) continue;
        if (symbol && fold(value, zero, low)) {
            changed = true;
            continue;
        }
        // An index whose readers all take the low part needs no base.
        if (value.opcode != Opcode::IndexedAddress) continue;
        const auto result = value.defs.front(), index = value.uses.back();
        const auto scale = std::get<machine::ImmediateOperand>(value.operands.back()).value;
        if (!std::has_single_bit(scale)) continue;
        std::vector<std::pair<Instruction*, Instruction>> accesses;
        const bool folds = std::ranges::all_of(readers[result.id], [&](Instruction* reader) {
            // The steps that displacements replaced are dead.
            if (reader->opcode == Opcode::PointerOffset && readers[reader->defs.front().id].empty()) return true;
            if (std::ranges::count(reader->uses, result) != 1 || reader->uses.front() != result) return false;
            accesses.emplace_back(reader, *reader);
            return fold(accesses.back().second, scale == 1 ? index : result, low);
        });
        if (!folds || accesses.empty()) continue;
        for (auto& [reader, access] : accesses) *reader = std::move(access);
        value.opcode = Opcode::Shl;
        value.uses = {index};
        value.operands = {register_operand(index),
                          immediate_operand(static_cast<std::uint64_t>(std::countr_zero(scale)), 0, index.mode)};
        changed = true;
    }
    return changed;
}

// Outside the large code model a symbol address is `lui %hi` plus a
// signed 16-bit `%lo`, and a load or store can add the low part in its
// displacement, after any index. A scalar global access then needs only
// the `lui`, which block-local CSE shares between accesses, and so does a
// global address whose every access, direct or through one index, uses
// one offset, or offsets that all lie within the object's alignment. The
// high part then takes the lowest offset, and no low part carries into
// it: assemblers and linkers pair a HI16 with a LO16 of its symbol whose
// addend is no lower than its own (as GCC's mips_offset_within_alignment_p
// relies on), in its own section, so one such access must share the high
// part's block, which stays in its part of a split function. Objects that
// a data base reaches keep their global accesses.
// A symbol whose address is not %hi and %lo: one in the GOT, or a
// thread-local one.
bool MachineLowerer::absolute_unreachable(const machine::SymbolOperand& symbol) const {
    return got_symbol(pic_, hir_, symbol) || thread_local_object(hir_, symbol) ||
        pcrel_object(subtarget_, options_, hir_, symbol);
}

// These reads are invariant after relocation and for the lifetime of
// the thread. The physical GOT read and RDHWR are selected after
// allocation; calls keep their separate, potentially lazy CALL16 reads.
bool MachineLowerer::pic_invariant(Opcode opcode) {
    return opcode == Opcode::LoadGot || opcode == Opcode::LoadGotPage ||
        opcode == Opcode::LoadGotDisp ||
        opcode == Opcode::LoadGotTpRel || opcode == Opcode::ThreadPointer;
}

bool MachineLowerer::split_pic_addresses(machine::Function& function) {
    if (pic_ == PicModel::None || naked_ || !options_.register_allocation ||
        (!options_.machine_cse && !options_.move_loop_invariants)) return false;
    bool changed = false;
    const machine::IntegerMode mode{static_cast<std::uint16_t>(hir_.address_bits)};
    const bool rela = new_abi(subtarget_);
    // Hand-written instructions can change UserLocal directly.
    const bool share_tls = std::none_of(function.blocks.begin(), function.blocks.end(),
        [](const auto& block) {
            return std::ranges::any_of(block.instructions,
                [](const auto& value) { return value.opcode == Opcode::Machine; });
        });
    for (auto& block : function.blocks) {
        std::vector<machine::Instruction> rewritten;
        rewritten.reserve(block.instructions.size());
        for (auto& value : block.instructions) {
            const auto opcode = decode_opcode(value.opcode);
            const bool address = opcode == Opcode::GlobalAddress;
            const bool load = opcode >= Opcode::GlobalLoadSigned && opcode <= Opcode::FglobalLoad;
            const bool store = opcode == Opcode::GlobalStore || opcode == Opcode::FglobalStore;
            const auto* sym = (address || load || store) && !value.operands.empty()
                ? std::get_if<machine::SymbolOperand>(&value.operands.front()) : nullptr;
            if (!sym || sym->jump_table || object_data_base(hir_, options_, *sym) ||
                pcrel_object(subtarget_, options_, hir_, *sym)) {
                rewritten.push_back(std::move(value));
                continue;
            }
            const auto* tls = thread_local_object(hir_, *sym);
            // TLS aggregates and other unsplit accesses still use their
            // original selector, including its fixed thread-pointer read.
            if (tls ? !share_tls : !got_symbol(pic_, hir_, *sym)) {
                rewritten.push_back(std::move(value));
                continue;
            }

            auto symbol = *sym;
            const auto emit = [&](Opcode op, std::vector<machine::Operand> operands,
                                  std::vector<machine::Register> uses = {}) {
                const auto reg = create_integer_temporary(function, mode, value.location, "pic.address");
                auto part = target_instruction(op, value.location);
                part.inline_site = value.inline_site;
                part.operands = std::move(operands);
                part.uses = std::move(uses);
                part.defs = {reg};
                rewritten.push_back(std::move(part));
                return reg;
            };
            using enum MipsRelocation;
            machine::Register base;
            std::optional<machine::Operand> displacement;
            if (tls) {
                const auto tp = emit(Opcode::ThreadPointer, {});
                thread_pointer_clobber(rewritten.back(), symbol.object);
                if (initial_exec(pic_, options_, *tls)) {
                    const auto offset = std::exchange(symbol.addend, 0);
                    const auto entry = emit(Opcode::LoadGotTpRel, {symbol});
                    base = emit(Opcode::Add, {register_operand(tp), register_operand(entry)}, {tp, entry});
                    if (offset) displacement = immediate_operand(static_cast<std::uint64_t>(offset),
                                                                 0, mode, true);
                } else {
                    base = emit(Opcode::TlsAddress, {symbol, register_operand(tp)}, {tp});
                    displacement = relocated(symbol, TpRelLo);
                }
                value.clobbers.clear();
            } else if (local_symbol(hir_, symbol)) {
                // For REL, the matching LO16 carries the GOT16 addend.
                // Both references keep the original symbol and addend.
                base = emit(rela ? Opcode::LoadGotPage : Opcode::LoadGot, {symbol});
                displacement = relocated(symbol, rela ? GotOfst : Lo);
            } else {
                const auto offset = std::exchange(symbol.addend, 0);
                base = emit(rela ? Opcode::LoadGotDisp : Opcode::LoadGot, {symbol});
                if (offset) displacement = immediate_operand(static_cast<std::uint64_t>(offset),
                                                             0, mode, true);
            }
            if (const auto* imm = displacement
                    ? std::get_if<machine::ImmediateOperand>(&*displacement) : nullptr;
                imm && !std::in_range<std::int16_t>(static_cast<std::int64_t>(imm->value))) {
                const auto delta = emit(Opcode::Constant, {*imm});
                base = emit(Opcode::Add, {register_operand(base), register_operand(delta)}, {base, delta});
                displacement.reset();
            }
            if (address && !displacement) {
                rewritten.back().defs = value.defs;
            } else {
                const auto source = store ? std::optional{value.uses.back()} : std::nullopt;
                if (source) {
                    value.opcode = opcode == Opcode::GlobalStore ? Opcode::PointerStore : Opcode::FpointerStore;
                    value.operands = {register_operand(base), register_operand(*source)};
                    value.uses = {base, *source};
                } else {
                    value.opcode = address ? Opcode::PointerOffset :
                        opcode == Opcode::GlobalLoadSigned ? Opcode::PointerLoadSigned :
                        opcode == Opcode::GlobalLoadUnsigned ? Opcode::PointerLoadUnsigned : Opcode::FpointerLoad;
                    value.operands = {register_operand(base)};
                    value.uses = {base};
                }
                if (displacement) value.operands.push_back(std::move(*displacement));
                rewritten.push_back(std::move(value));
            }
            changed = true;
        }
        block.instructions = std::move(rewritten);
    }
    return changed;
}

bool MachineLowerer::reuse_pic_values(machine::Function& function) {
    if (pic_ == PicModel::None || !options_.register_allocation || naked_)
        return false;
    const auto candidate = [](const machine::Instruction& value) {
        return pic_invariant(decode_opcode(value.opcode)) && value.defs.size() == 1 &&
            value.defs.front().kind == machine::RegisterKind::Virtual && value.uses.empty();
    };
    if (std::ranges::none_of(function.blocks, [&](const auto& block) {
            return std::ranges::any_of(block.instructions, candidate);
        })) return false;

    const auto palette = allocatable_gprs(function);
    // Leave room for fixed operands and scratch ranges added by allocation.
    if (palette.size() <= 2) return false;
    const auto capacity = palette.size() - 2;
    const auto integer = [&](machine::Register reg) -> std::optional<std::size_t> {
        if (reg.kind != machine::RegisterKind::Virtual ||
            function.virtual_register_classes[reg.id] != machine::VirtualRegisterClass::Integer)
            return std::nullopt;
        return reg.id;
    };
    const auto live = native::compute_liveness(function, function.virtual_registers.size(),
                                               integer, phi_instruction);
    const Dominance dominance(function.blocks.size(), function.entry.value,
        [&](auto id) -> const auto& { return function.blocks[id].successors; },
        [&](auto id) -> const auto& { return function.blocks[id].predecessors; });
    const auto count = function.blocks.size();
    std::vector<std::size_t> pressure(count);
    for (const auto& block : function.blocks) {
        native::walk_liveness(block, live.blocks[live.index(block.id)], integer, phi_instruction,
            [&](std::size_t, const auto& before, const auto& after) {
                std::size_t input = 0, output = 0;
                before.each([&](std::size_t) { ++input; });
                after.each([&](std::size_t) { ++output; });
                auto& peak = pressure[block.id.value];
                peak = std::max({peak, input, output});
            });
    }

    struct Available {
        const machine::Instruction* value;
        std::uint32_t block;
    };
    std::vector<std::vector<Available>> available(count);
    std::vector<std::uint32_t> blocks{function.entry.value};
    // Charge the extended range on every path from the dominating
    // definition to the read. A join can have room on only one side.
    std::vector<std::uint32_t> path;
    std::vector<std::size_t> visited(count);
    std::size_t search = 0;
    const auto reserve = [&](std::uint32_t definition, std::uint32_t use) {
        path.assign(1, use);
        visited[use] = ++search;
        for (std::size_t i = 0; i < path.size(); ++i) {
            const auto id = path[i];
            if (pressure[id] >= capacity) return false;
            if (id == definition) continue;
            for (const auto pred : function.blocks[id].predecessors) {
                if (!dominance.reachable(pred.value) || visited[pred.value] == search) continue;
                visited[pred.value] = search;
                path.push_back(pred.value);
            }
        }
        for (const auto id : path) ++pressure[id];
        return true;
    };
    bool changed = false;
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        const auto id = blocks[index];
        auto& block = function.blocks[id];
        auto& values = available[id];
        if (const auto parent = dominance.immediate_dominator(id))
            values = available[*parent];
        for (auto& value : block.instructions) {
            if (!candidate(value)) continue;
            const auto found = std::ranges::find_if(values, [&](const auto& old) {
                return old.value->opcode == value.opcode && old.value->operands == value.operands;
            });
            if (found != values.end()) {
                if (reserve(found->block, id)) {
                    const auto site = value.inline_site;
                    value = copy_instruction(value.defs.front(), found->value->defs.front(), value.location);
                    value.inline_site = site;
                    value.opcode = Opcode::PicCopy;
                    changed = true;
                    continue;
                }
                *found = {&value, id};
            } else {
                if (values.size() == palette.size()) values.erase(values.begin());
                values.push_back({&value, id});
            }
        }
        const auto& children = dominance.children(id);
        blocks.insert(blocks.end(), children.begin(), children.end());
    }
    if (changed) {
        (void)native::propagate_virtual_register_copies(function,
            [](const auto& value) { return value.opcode == Opcode::PicCopy; });
    }
    return changed;
}

// Word-valued GPR results stay sign-extended on MIPS64. LWUPC is
// for the distinct case of a load followed by a widening zero-extension.
bool MachineLowerer::fold_pcrel_word_extensions(machine::Function& function) const {
    if (options_.code_model != CodeModel::Tiny || !subtarget_.has_feature(Feature::Mips64r6))
        return false;
    std::vector<unsigned> uses(function.virtual_registers.size());
    for (const auto& block : function.blocks)
        for (const auto& value : block.instructions)
            for (const auto* registers : {&value.uses, &value.live_across_call})
                for (const auto reg : *registers)
                    if (reg.kind == machine::RegisterKind::Virtual) ++uses[reg.id];

    // select_bit_fields extracts the word instead of shifting twice.
    const auto extends_word = [](const machine::Instruction& value) {
        const auto field = [&](std::size_t index) {
            return std::get<machine::ImmediateOperand>(value.operands[index]).value;
        };
        return value.opcode == Opcode::Zext ||
               (value.opcode == Opcode::Extract && field(1) == 0 && field(2) == 32);
    };
    bool changed = false;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        for (std::size_t i = 1; i < code.size(); ++i) {
            auto& load = code[i - 1];
            const auto& extend = code[i];
            if (load.opcode != Opcode::GlobalLoadUnsigned || load.defs.size() != 1 ||
                !extends_word(extend) || extend.defs.front().mode.bits != 64 ||
                extend.uses.front() != load.defs.front()) continue;
            const auto word = load.defs.front();
            const auto* symbol = std::get_if<machine::SymbolOperand>(&load.operands.front());
            if (word.kind != machine::RegisterKind::Virtual || word.mode.bits != 32 ||
                uses[word.id] != 1 || !symbol || object_data_base(hir_, options_, *symbol) ||
                !pcrel_object(subtarget_, options_, hir_, *symbol)) continue;
            load.opcode = Opcode::GlobalLoadZeroWord;
            load.defs = extend.defs;
            load.result_extension = extend.result_extension;
            load.result_composition = extend.result_composition;
            code.erase(code.begin() + static_cast<std::ptrdiff_t>(i));
            changed = true;
        }
    }
    return changed;
}

bool MachineLowerer::split_global_addresses(machine::Function& function) {
    if (!options_.combine_addresses && !naked_) return false;
    if (low_addresses(subtarget_, options_)) return fold_low_addresses(function);
    bool changed = fold_data_base_addresses(function);
    if (!naked_) changed = fold_pcrel_word_extensions(function) || changed;
    changed = split_pic_addresses(function) || changed;
    if (hir_.address_bits > 32 &&
        options_.code_model == CodeModel::Large) {
        return changed;
    }
    // Word pairs and MIPS I doubleword FPR halves address two words.
    const auto accepts_low_part = [&](const machine::Instruction& value) {
        switch (decode_opcode(value.opcode)) {
        case Opcode::PointerLoadSigned:
        case Opcode::PointerLoadUnsigned:
        case Opcode::IndexedLoadSigned:
        case Opcode::IndexedLoadUnsigned:
        case Opcode::GlobalLoadSigned:
        case Opcode::GlobalLoadUnsigned:
            return value.defs.size() == 1 &&
                (value.defs.front().mode.bits <= 32 ||
                 subtarget_.has_feature(Feature::Mips3));
        case Opcode::FpointerLoad:
        case Opcode::FindexedLoad:
        case Opcode::FglobalLoad:
            return value.defs.size() == 1 &&
                (value.defs.front().mode.bits <= 32 ||
                 subtarget_.has_feature(Feature::Mips2));
        case Opcode::PointerStore:
        case Opcode::GlobalStore:
            return !value.uses.empty() &&
                (value.uses.back().mode.bits <= 32 ||
                 subtarget_.has_feature(Feature::Mips3));
        case Opcode::FpointerStore:
        case Opcode::FglobalStore:
            return !value.uses.empty() &&
                (value.uses.back().mode.bits <= 32 ||
                 subtarget_.has_feature(Feature::Mips2));
        default: return false;
        }
    };
    const auto virtual_id = [&](machine::Register value)
        -> std::optional<std::uint32_t> {
        return value.kind == machine::RegisterKind::Virtual &&
                value.id < function.virtual_registers.size()
            ? std::optional<std::uint32_t>{value.id}
            : std::nullopt;
    };

    struct Position {
        std::size_t block{};
        std::size_t index{};
        bool operator==(const Position&) const = default;
    };
    std::vector<std::vector<Position>> users(
        function.virtual_registers.size());
    for (std::size_t block = 0; block < function.blocks.size(); ++block) {
        const auto& instructions = function.blocks[block].instructions;
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            const auto& value = instructions[index];
            const auto note = [&](machine::Register reg) {
                const auto id = virtual_id(reg);
                if (id && (users[*id].empty() ||
                           users[*id].back() != Position{block, index})) {
                    users[*id].push_back({block, index});
                }
            };
            for (const auto use : value.uses) note(use);
            for (const auto live : value.live_across_call) note(live);
            for (const auto& operand : value.operands) {
                if (const auto* reg =
                        std::get_if<machine::RegisterOperand>(&operand)) {
                    note(reg->value);
                }
            }
        }
    }
    const auto at = [&](Position position) -> machine::Instruction& {
        return function.blocks[position.block]
            .instructions[position.index];
    };
    // Pure values left behind by displacement folding die later.
    const auto dead = [&](const machine::Instruction& value) {
        return value.kind == machine::InstructionKind::Target &&
            !value.may_load && !value.may_store &&
            !value.has_side_effects && !value.patch &&
            !value.defs.empty() &&
            std::all_of(value.defs.begin(), value.defs.end(),
                        [&](machine::Register definition) {
                            const auto id = virtual_id(definition);
                            return id && users[*id].empty();
                        });
    };
    // Accepts `user` when it reads `address` only as its base register
    // and adds `displacement` to it.
    const auto base_only = [&](const machine::Instruction& user,
                               machine::Register address) {
        return !user.uses.empty() && user.uses.front() == address &&
            std::count(user.uses.begin(), user.uses.end(), address) == 1 &&
            user.live_across_call.empty();
    };
    const auto displacement = [](const machine::Instruction& user)
        -> std::optional<std::uint64_t> {
        switch (decode_opcode(user.opcode)) {
        case Opcode::IndexedLoadSigned:
        case Opcode::IndexedLoadUnsigned:
        case Opcode::FindexedLoad:
            return user.operands.size() == 3
                ? std::optional<std::uint64_t>{0} : std::nullopt;
        default: break;
        }
        const auto* immediate =
            std::get_if<machine::ImmediateOperand>(&user.operands.back());
        const auto value = immediate ? immediate->value : 0U;
        if (value > static_cast<std::uint64_t>(
                        std::numeric_limits<std::int16_t>::max())) {
            return std::nullopt;
        }
        return value;
    };
    const auto indexed_load = [](Opcode opcode) {
        return opcode == Opcode::IndexedLoadSigned ||
            opcode == Opcode::IndexedLoadUnsigned ||
            opcode == Opcode::FindexedLoad;
    };
    const auto pointer_access = [](Opcode opcode) {
        return opcode == Opcode::PointerLoadSigned ||
            opcode == Opcode::PointerLoadUnsigned ||
            opcode == Opcode::FpointerLoad ||
            opcode == Opcode::PointerStore ||
            opcode == Opcode::FpointerStore;
    };
    const auto add_low_part = [&](machine::Instruction& user,
                                  const machine::SymbolOperand& low) {
        if (indexed_load(decode_opcode(user.opcode))) {
            user.operands.insert(user.operands.begin() + 2, low);
        } else if (std::holds_alternative<machine::ImmediateOperand>(
                       user.operands.back())) {
            user.operands.back() = low;
        } else {
            user.operands.push_back(low);
        }
    };

    for (auto& block : function.blocks) {
        for (auto& value : block.instructions) {
            if (decode_opcode(value.opcode) != Opcode::GlobalAddress ||
                value.defs.size() != 1 || value.operands.size() != 1) {
                continue;
            }
            const auto* symbol =
                std::get_if<machine::SymbolOperand>(&value.operands[0]);
            const auto address = value.defs.front();
            const auto id = virtual_id(address);
            if (!symbol || symbol->is_function || !symbol->object || !id ||
                object_data_base(hir_, options_, *symbol) || absolute_unreachable(*symbol)) {
                continue;
            }
            // Accesses that add the low part, directly or after an
            // IndexedAddress that only feeds such accesses.
            std::vector<std::pair<Position, std::uint64_t>> accesses;
            const auto access = [&](Position position,
                                    machine::Register base) {
                const auto& user = at(position);
                const auto opcode = decode_opcode(user.opcode);
                if ((!pointer_access(opcode) && !indexed_load(opcode)) ||
                    !accepts_low_part(user) || !base_only(user, base)) {
                    return false;
                }
                const auto added = displacement(user);
                if (!added) return false;
                accesses.emplace_back(position, *added);
                return true;
            };
            bool foldable = !users[*id].empty();
            for (const auto position : users[*id]) {
                const auto& user = at(position);
                if (!foldable || dead(user) || access(position, address)) {
                    continue;
                }
                const auto index = user.defs.empty()
                    ? std::nullopt : virtual_id(user.defs.front());
                foldable =
                    decode_opcode(user.opcode) == Opcode::IndexedAddress &&
                    user.defs.size() == 1 && index &&
                    base_only(user, address) && !users[*index].empty() &&
                    std::all_of(users[*index].begin(),
                                users[*index].end(),
                                [&](Position nested) {
                                    return dead(at(nested)) ||
                                        access(nested,
                                               user.defs.front());
                                });
            }
            if (!foldable || accesses.empty()) continue;
            const auto [lowest, highest] = std::minmax_element(
                accesses.begin(), accesses.end(),
                [](const auto& left, const auto& right) {
                    return left.second < right.second;
                });
            const auto first = static_cast<std::int64_t>(lowest->second);
            if (lowest->second != highest->second) {
                const auto& object = hir_.object(*symbol->object);
                const auto alignment = std::min<std::uint64_t>(
                    0x8000U,
                    std::max<std::uint64_t>(
                        hir::natural_alignment(hir_, object.type,
                                               subtarget_.target())
                            .value_or(1),
                        object.minimum_alignment));
                const auto here = static_cast<std::size_t>(
                    &block - function.blocks.data());
                if (symbol->addend < 0 ||
                    static_cast<std::uint64_t>(symbol->addend) +
                            highest->second >= alignment ||
                    std::none_of(accesses.begin(), accesses.end(),
                                 [&](const auto& item) {
                                     return item.first.block == here;
                                 })) {
                    continue;
                }
            }
            const auto base = *symbol;
            auto high = base;
            high.addend += first;
            value.opcode = Opcode::GlobalHigh;
            value.operands = {high};
            for (const auto& [position, added] : accesses) {
                auto low = base;
                low.addend += static_cast<std::int64_t>(added);
                add_low_part(at(position), low);
            }
            changed = true;
        }
    }

    const machine::IntegerMode address_mode{
        static_cast<std::uint16_t>(hir_.address_bits)};
    for (auto& block : function.blocks) {
        std::vector<machine::Instruction> rewritten;
        rewritten.reserve(block.instructions.size());
        for (auto& value : block.instructions) {
            const auto opcode = decode_opcode(value.opcode);
            const bool global_access =
                opcode == Opcode::GlobalLoadSigned ||
                opcode == Opcode::GlobalLoadUnsigned ||
                opcode == Opcode::FglobalLoad ||
                opcode == Opcode::GlobalStore ||
                opcode == Opcode::FglobalStore;
            const auto* symbol = global_access && !value.operands.empty()
                ? std::get_if<machine::SymbolOperand>(&value.operands[0])
                : nullptr;
            if (!symbol || !accepts_low_part(value) ||
                object_data_base(hir_, options_, *symbol) || absolute_unreachable(*symbol)) {
                rewritten.push_back(std::move(value));
                continue;
            }
            const auto low = *symbol;
            const auto high = create_integer_temporary(
                function, address_mode, value.location, "global.high");
            auto lui = target_instruction(Opcode::GlobalHigh,
                                          value.location);
            lui.inline_site = value.inline_site;
            // Address preparation can move ahead of earlier
            // assignments, even out of the loop. Step at the access.
            if (!lui.inline_site && !lui.location.inline_origin) lui.location = {};
            lui.take_debug_place(value);
            lui.operands = {low};
            lui.defs = {high};
            rewritten.push_back(std::move(lui));
            if (opcode == Opcode::GlobalStore ||
                opcode == Opcode::FglobalStore) {
                const auto source = value.uses.back();
                value.opcode = opcode == Opcode::GlobalStore
                    ? Opcode::PointerStore : Opcode::FpointerStore;
                value.operands = {register_operand(high),
                                  register_operand(source), low};
                value.uses = {high, source};
            } else {
                value.opcode = opcode == Opcode::GlobalLoadSigned
                    ? Opcode::PointerLoadSigned
                    : opcode == Opcode::GlobalLoadUnsigned
                          ? Opcode::PointerLoadUnsigned
                          : Opcode::FpointerLoad;
                value.operands = {register_operand(high), low};
                value.uses = {high};
            }
            rewritten.push_back(std::move(value));
            changed = true;
        }
        block.instructions = std::move(rewritten);
    }
    return changed;
}

} // namespace detail

} // namespace cross::mips
