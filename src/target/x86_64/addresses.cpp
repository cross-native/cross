// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/variable_locations.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

// Folding a pointer needed by a copy or phi can make the allocator
// carry both the pointer and its components across the same call.
native::DenseSet MachineLowerer::call_live_addresses() const {
    native::DenseSet keep(current_.virtual_registers.size());
    if (!allocates_registers() || options_.optimize_for != OptimizationGoal::Speed) return keep;
    native::DenseSet addresses(current_.virtual_registers.size());
    native::DenseSet copied(current_.virtual_registers.size());
    std::vector<std::uint32_t> indices(current_.virtual_registers.size());
    std::vector<const machine::Block*> calls;
    for (const auto& block : current_.blocks) {
        bool call = false;
        for (const auto& op : block.instructions) {
            if (op.kind == machine::InstructionKind::Call) call = true;
            if (op.opcode == Opcode::IndexedAddress && op.defs.size() == 1 && op.uses.size() == 2 &&
                op.defs.front().kind == machine::RegisterKind::Virtual &&
                op.uses[1].kind == machine::RegisterKind::Virtual) {
                addresses.insert(op.defs.front().id);
                indices[op.defs.front().id] = op.uses[1].id;
            }
            if (phi_instruction(op) || op.kind == machine::InstructionKind::Copy)
                for (const auto use : op.uses)
                    if (use.kind == machine::RegisterKind::Virtual) copied.insert(use.id);
        }
        if (call) calls.push_back(&block);
    }
    addresses.intersect(copied);
    if (calls.empty() || !addresses.count()) return keep;
    const auto live = native::virtual_liveness(current_, phi_instruction);
    const auto identity = [](machine::Register reg) -> std::optional<std::size_t> {
        if (reg.kind == machine::RegisterKind::Virtual) return reg.id;
        return {};
    };
    for (const auto* block : calls) {
        native::walk_liveness(*block, live.blocks[live.index(block->id)], identity, phi_instruction,
            [&](std::size_t i, const auto& before, const auto& after) {
                if (block->instructions[i].kind != machine::InstructionKind::Call) return;
                after.each([&](std::size_t id) {
                    // A loop may still need the index for its next
                    // iteration. Retaining the address then saves no
                    // index lifetime and can serialize a load on LEA.
                    if (addresses.contains(id) && before.contains(id) && !after.contains(indices[id]))
                        keep.insert(id);
                });
            });
    }
    return keep;
}

// A scalar pointer access through `base + constant * scale` addresses
// `displacement(base)` instead, wherever the address is defined and
// however many uses it has, also through a chain of such addresses, such
// as a member of a record element, while the displacements sum to 32
// bits; the index is never materialized. Such an address that something
// else reads, such as a pointer recurrence, adds its displacement.
void MachineLowerer::fold_constant_index_addresses(const native::DenseSet& keep) {
    std::unordered_map<std::uint32_t, std::int64_t> constants;
    struct Address {
        machine::Instruction* definition;
        bool preserve_carry;
    };
    std::unordered_map<std::uint32_t, Address> addresses;
    for (auto& block : current_.blocks) {
        bool carry = false;
        for (auto& instruction : block.instructions) {
            if (instruction.opcode == Opcode::AddWithCarry ||
                instruction.opcode == Opcode::SubWithBorrow) {
                carry = instruction.defs.size() == 2 &&
                    instruction.defs[1] == machine::Register::physical_register(flags_storage, machine::i64);
                continue;
            }
            if (instruction.defs.size() != 1 ||
                instruction.defs.front().kind != machine::RegisterKind::Virtual) {
                continue;
            }
            const auto id = instruction.defs.front().id;
            if (instruction.opcode == Opcode::Constant &&
                instruction.defs.front().mode.bits == 64 &&
                !instruction.operands.empty()) {
                if (const auto* immediate = std::get_if<machine::ImmediateOperand>(
                        &instruction.operands.front())) {
                    constants[id] = static_cast<std::int64_t>(immediate->value);
                }
            } else if (instruction.opcode == Opcode::IndexedAddress &&
                       instruction.uses.size() == 2 &&
                       instruction.operands.size() == 3 &&
                       !instruction.patch && !instruction.has_side_effects) {
                addresses[id] = {&instruction, carry};
            }
        }
    }
    // The displacement of a constant-index address, when it is one
    // that fits 32 bits.
    const auto offset = [&](const machine::Instruction& definition)
        -> std::optional<std::int64_t> {
        const auto index = definition.uses[1];
        const auto constant = index.kind == machine::RegisterKind::Virtual
            ? constants.find(index.id) : constants.end();
        const auto* scale = std::get_if<machine::ImmediateOperand>(
            &definition.operands[2]);
        if (constant == constants.end() || !scale ||
            scale->value > static_cast<std::uint64_t>(
                               std::numeric_limits<std::int32_t>::max())) {
            return std::nullopt;
        }
        const auto displacement =
            static_cast<__int128_t>(constant->second) *
            static_cast<__int128_t>(scale->value);
        if (displacement < std::numeric_limits<std::int32_t>::min() ||
            displacement > std::numeric_limits<std::int32_t>::max()) {
            return std::nullopt;
        }
        return static_cast<std::int64_t>(displacement);
    };
    for (auto& block : current_.blocks) {
        for (auto& consumer : block.instructions) {
            const bool load = consumer.opcode == Opcode::PointerLoad ||
                              consumer.opcode == Opcode::FpointerLoad ||
                              consumer.opcode == Opcode::VpointerLoad;
            const bool store = consumer.opcode == Opcode::PointerStore ||
                               consumer.opcode == Opcode::FpointerStore ||
                               consumer.opcode == Opcode::VpointerStore;
            const auto plain = load ? 1U : 2U;
            if ((!load && !store) || consumer.patch ||
                (consumer.operands.size() != plain &&
                 consumer.operands.size() != plain + 1U) ||
                consumer.uses.empty()) {
                continue;
            }
            std::int64_t displacement = 0;
            if (consumer.operands.size() != plain) {
                const auto* existing = std::get_if<machine::ImmediateOperand>(
                    &consumer.operands.back());
                if (!existing) continue;
                displacement = static_cast<std::int64_t>(existing->value);
            }
            bool folded = false;
            while (consumer.uses.front().kind ==
                   machine::RegisterKind::Virtual) {
                const auto address =
                    addresses.find(consumer.uses.front().id);
                if (address == addresses.end() || keep.contains(address->first)) break;
                const auto& definition = *address->second.definition;
                const auto bytes = offset(definition);
                if (!bytes) break;
                const auto sum = static_cast<__int128_t>(displacement) + *bytes;
                if (sum < std::numeric_limits<std::int32_t>::min() ||
                    sum > std::numeric_limits<std::int32_t>::max()) {
                    break;
                }
                displacement = static_cast<std::int64_t>(sum);
                consumer.uses.front() = definition.uses[0];
                consumer.operands.front() = definition.operands.front();
                folded = true;
            }
            if (!folded) continue;
            const machine::ImmediateOperand immediate{
                static_cast<std::uint64_t>(displacement), 0, machine::i64,
                true};
            if (consumer.operands.size() == plain) {
                consumer.operands.push_back(immediate);
            } else {
                consumer.operands.back() = immediate;
            }
        }
    }
    for (const auto& [id, address] : addresses) {
        auto& instruction = *address.definition;
        const auto bytes = offset(instruction);
        if (!bytes) continue;
        // Loads and stores can take the displacement, but the address
        // itself may survive. Keep its flag-preserving LEA between
        // carry steps instead of introducing a flag-writing ADD.
        if (*bytes != 0 && address.preserve_carry) continue;
        const auto base = instruction.uses[0];
        instruction.uses = {base};
        instruction.clobbers.clear();
        if (*bytes == 0) {
            instruction.opcode = Opcode::Reinterpret;
            instruction.operands = {machine::RegisterOperand{base}};
            continue;
        }
        instruction.opcode = Opcode::AddImm;
        instruction.operands = {
            machine::RegisterOperand{base},
            machine::ImmediateOperand{static_cast<std::uint64_t>(*bytes), 0,
                                      machine::i64, true}};
    }
}

// An element stride LEA cannot encode that is a power of two scales the
// index with a shift of its own, so the address is base plus the
// shifted index, which accesses at a displacement from it can read.
void MachineLowerer::split_indexed_address_scales(const std::vector<unsigned>& uses) {
    std::vector<bool> rescaled(uses.size());
    for (auto& block : current_.blocks) {
        std::unordered_map<std::uint32_t, std::size_t> definitions;
        const auto single = [&](machine::Register reg, machine::TargetOpcodeId opcode)
            -> machine::Instruction* {
            if (reg.kind != machine::RegisterKind::Virtual || uses[reg.id] != 1) return nullptr;
            const auto it = definitions.find(reg.id);
            if (it == definitions.end()) return nullptr;
            auto& op = block.instructions[it->second];
            return op.opcode == opcode && op.uses.size() == 1 && !op.patch && !op.has_side_effects
                ? &op : nullptr;
        };
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            auto& address = block.instructions[index];
            if ((address.opcode == Opcode::ShrUImm || address.opcode == Opcode::AndImm ||
                 address.opcode == Opcode::Zext || address.opcode == Opcode::Sext ||
                 address.opcode == Opcode::MulImm) && address.defs.size() == 1 &&
                address.defs.front().kind == machine::RegisterKind::Virtual)
                definitions[address.defs.front().id] = index;
            const auto* scale = address.opcode == Opcode::IndexedAddress &&
                                        address.uses.size() == 2 &&
                                        address.operands.size() == 3 &&
                                        !address.patch
                ? std::get_if<machine::ImmediateOperand>(
                      &address.operands[2])
                : nullptr;
            if (!scale || scale->high != 0 || !std::has_single_bit(scale->value) ||
                scale->value > (std::uint64_t{1} << 30U) ||
                address.uses[1].kind != machine::RegisterKind::Virtual ||
                address.uses[1].mode.bits != 64) {
                continue;
            }
            // An unsigned byte or word times a legal scale still
            // fits in a signed dword. Move the multiply past the
            // extension and into the address. An arbitrary dword
            // could wrap or change sign before it is widened.
            if (scale->value <= 8) {
                auto* wide = single(address.uses[1], Opcode::Sext);
                if (!wide) wide = single(address.uses[1], Opcode::Zext);
                auto* mul = wide && wide->uses.front().mode == machine::i32
                    ? single(wide->uses.front(), Opcode::MulImm) : nullptr;
                auto* narrow = mul ? single(mul->uses.front(), Opcode::Zext) : nullptr;
                if (!narrow || narrow->uses.front().mode.bits > 16) continue;
                const auto factor = std::get<machine::ImmediateOperand>(mul->operands.back());
                if (factor.high || !std::has_single_bit(factor.value) || factor.value > 8 / scale->value)
                    continue;
                wide->opcode = Opcode::Zext;
                wide->uses.front() = mul->uses.front();
                wide->operands.front() = mul->operands.front();
                rescaled[wide->defs.front().id] = true;
                address.operands[2] = immediate_operand(scale->value * factor.value, 0, machine::i64);
                continue;
            }
            // Absorb the part of a stride above the largest SIB scale
            // into a masked field extraction. No set bit may be lost
            // before the dword is widened.
            auto* extend = single(address.uses[1], Opcode::Zext);
            auto* mask = extend && extend->uses.front().mode.bits == 32
                ? single(extend->uses.front(), Opcode::AndImm) : nullptr;
            auto* right = mask ? single(mask->uses.front(), Opcode::ShrUImm) : nullptr;
            if (right && right->uses.front().mode.bits == 32) {
                const auto bits = static_cast<unsigned>(std::countr_zero(scale->value)) - 3U;
                auto& count = std::get<machine::ImmediateOperand>(right->operands.back());
                auto& field = std::get<machine::ImmediateOperand>(mask->operands.back());
                if (count.value > bits && count.value < 32 &&
                    field.value <= (std::numeric_limits<std::uint32_t>::max() >> bits)) {
                    count.value -= bits;
                    field.value <<= bits;
                    for (const auto* part : {right, mask, extend}) rescaled[part->defs.front().id] = true;
                    address.operands[2] = immediate_operand(8, 0, machine::i64);
                    continue;
                }
            }
            const auto mode = address.uses[1].mode;
            const machine::VirtualRegisterId id{static_cast<std::uint32_t>(
                current_.virtual_registers.size())};
            current_.virtual_registers.push_back(mode);
            current_.virtual_register_assignments.push_back(std::nullopt);
            current_.rematerialized_immediates.push_back(std::nullopt);
            current_.virtual_register_classes.push_back(
                machine::VirtualRegisterClass::Integer);
            machine::StackSlot spill;
            spill.id = {static_cast<std::uint32_t>(
                current_.stack_slots.size())};
            spill.kind = machine::StackSlotKind::Spill;
            spill.size = mode_bytes(mode);
            spill.alignment = mode_alignment(mode);
            spill.location = address.location;
            spill.name = "$v" + std::to_string(id.value);
            spill.spill_for = id;
            current_.stack_slots.push_back(std::move(spill));
            const auto shifted = machine::Register::virtual_register(id, mode);
            auto shift = target_instruction(Opcode::ShlImm, address.location);
            shift.uses = {address.uses[1]};
            shift.operands = {machine::RegisterOperand{address.uses[1]},
                              immediate_operand(static_cast<std::uint64_t>(
                                  std::countr_zero(scale->value)), 0,
                                  machine::i64)};
            shift.defs = {shifted};
            declare_home_staging(shift);
            address.uses[1] = shifted;
            address.operands[1] = machine::RegisterOperand{shifted};
            address.operands[2] = immediate_operand(1, 0, machine::i64);
            block.instructions.insert(
                block.instructions.begin() +
                    static_cast<std::ptrdiff_t>(index),
                std::move(shift));
            ++index;
        }
    }
    native::discard_debug_values(current_, rescaled);
}

// A disp32 costs three bytes more than a disp8 at each use. For a
// cluster of far fields form one nearby base. Leave room for the LEA
// and a save/restore pair even if some addresses fold away later.
void MachineLowerer::group_far_offsets() {
    using Kind = machine::InstructionKind;
    constexpr unsigned minimum = 8;
    struct Access {
        std::int64_t displacement;
        machine::Instruction* instruction;
    };
    struct Base {
        const machine::Instruction* definition{};
        unsigned definitions{};
        std::vector<Access> accesses;
    };
    std::vector<Base> bases(current_.virtual_registers.size());
    for (auto& block : current_.blocks) {
        for (auto& op : block.instructions) {
            for (auto def : op.defs) {
                if (def.kind != machine::RegisterKind::Virtual) continue;
                auto& base = bases[def.id];
                base.definition = &op;
                ++base.definitions;
            }
            if (op.kind != Kind::Target || op.patch || op.uses.empty() || op.operands.size() < 2) continue;
            const auto source = op.uses.front();
            if (source.kind != machine::RegisterKind::Virtual || source.mode != machine::i64 ||
                op.operands.front() != register_operand(source)) continue;
            std::size_t operands = 0;
            switch (decode_opcode(op.opcode)) {
            case Opcode::PointerLoad: case Opcode::FpointerLoad: operands = 2; break;
            case Opcode::PointerStore: case Opcode::FpointerStore: operands = 3; break;
            case Opcode::IndexedLoad: case Opcode::FindexedLoad: operands = 4; break;
            case Opcode::IndexedStore: case Opcode::FindexedStore: operands = 5; break;
            case Opcode::AddImm:
                if (op.defs.size() == 1 && op.defs.front().mode == machine::i64 &&
                    !op.has_side_effects) operands = 2;
                break;
            default: break;
            }
            if (op.operands.size() != operands) continue;
            const auto* imm = std::get_if<machine::ImmediateOperand>(&op.operands.back());
            if (!imm || imm->mode != machine::i64) continue;
            const auto d = static_cast<std::int64_t>(imm->value);
            if (std::in_range<std::int8_t>(d) || !std::in_range<std::int32_t>(d)) continue;
            bases[source.id].accesses.push_back({d, &op});
        }
    }
    std::optional<InsertionPoints> points;
    Additions additions;
    for (auto& base : bases) {
        auto& group = base.accesses;
        if (group.size() < minimum || base.definitions != 1) continue;
        const auto& def = *base.definition;
        if ((def.kind != Kind::Target && def.kind != Kind::Copy) || def.patch ||
            def.defs.size() != 1 || def.opcode == Opcode::Phi) continue;
        const auto source = def.defs.front();
        if (!points) points = insertion_points();
        const auto* anchor = points->after_definition[source.id];
        if (!anchor) continue;
        std::ranges::sort(group, {}, &Access::displacement);
        for (std::size_t first = 0, end = 0; first + minimum <= group.size();) {
            while (end < group.size() && group[end].displacement - group[first].displacement < 256) ++end;
            if (end - first < minimum) {
                ++first;
                continue;
            }
            // Keep the median at zero when both ends still fit.
            const auto center = std::clamp(group[first + (end - first) / 2].displacement,
                group[end - 1].displacement - 127, group[first].displacement + 128);
            const auto nearby = integer_temporary(machine::i64, def.location);
            auto address = target_instruction(Opcode::AddImm, def.location);
            address.inline_site = def.inline_site;
            address.uses = {source};
            address.defs = {nearby};
            address.operands = {register_operand(source),
                immediate_operand(static_cast<std::uint64_t>(center), 0, machine::i64, true)};
            additions[anchor].push_back(std::move(address));
            for (; first < end; ++first) {
                auto& op = *group[first].instruction;
                op.uses.front() = nearby;
                op.operands.front() = register_operand(nearby);
                const auto delta = group[first].displacement - center;
                if (!delta && op.opcode == Opcode::AddImm) {
                    op.opcode = Opcode::Reinterpret;
                    op.operands.pop_back();
                } else {
                    op.operands.back() = immediate_operand(static_cast<std::uint64_t>(delta), 0, machine::i64, true);
                }
            }
        }
    }
    insert_after(additions);
}

void MachineLowerer::fold_indexed_memory_addresses() {
    if (!options_.combine_addresses) return;
    const auto keep = call_live_addresses();
    fold_constant_index_addresses(keep);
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
    split_indexed_address_scales(uses);
    uses.resize(current_.virtual_registers.size(), 1);
    const auto folded_opcode = [](machine::TargetOpcodeId opcode) {
        if (opcode == Opcode::PointerLoad) {
            return machine::TargetOpcodeId{Opcode::IndexedLoad};
        }
        if (opcode == Opcode::FpointerLoad) {
            return machine::TargetOpcodeId{Opcode::FindexedLoad};
        }
        if (opcode == Opcode::VpointerLoad) {
            return machine::TargetOpcodeId{Opcode::VindexedLoad};
        }
        if (opcode == Opcode::VpointerStore) {
            return machine::TargetOpcodeId{Opcode::VindexedStore};
        }
        if (opcode == Opcode::FpointerStore) {
            return machine::TargetOpcodeId{Opcode::FindexedStore};
        }
        if (opcode == Opcode::PointerStore) {
            return machine::TargetOpcodeId{Opcode::IndexedStore};
        }
        return machine::TargetOpcodeId{};
    };
    // An address folds into every memory access that uses it, in any
    // block: its base and index are available wherever it is. One used
    // only by the access is removed here, others by dead-value cleanup.
    struct IndexedAddress {
        machine::BlockId block;
        std::size_t index{};
        machine::Instruction instruction;
    };
    // For byte addressing, base + (bias + index) can use a live
    // (base + bias) directly. Only reassociate full address-width
    // sums: a narrower sum can wrap before extension.
    const auto wide = [](machine::Register reg) {
        return reg.kind == machine::RegisterKind::Virtual && reg.mode == machine::i64;
    };
    const auto sum_key = [](machine::Register a, machine::Register b) {
        return std::pair{std::min(a.id, b.id), std::max(a.id, b.id)};
    };
    std::map<std::pair<std::uint32_t, std::uint32_t>, machine::Register> sums;
    std::optional<native::MachineLiveness> live;
    std::unordered_map<std::uint32_t, IndexedAddress> addresses;
    const bool reuse_sums = options_.optimize_for == OptimizationGoal::Speed && allocates_registers();
    for (const auto& block : current_.blocks) {
        for (std::size_t index = 0;
             index < block.instructions.size(); ++index) {
            const auto& instruction = block.instructions[index];
            if (reuse_sums && instruction.opcode == Opcode::Add && !instruction.patch &&
                instruction.defs.size() == 1 && wide(instruction.defs.front()) &&
                instruction.uses.size() == 2 && wide(instruction.uses[0]) && wide(instruction.uses[1]))
                sums.emplace(sum_key(instruction.uses[0], instruction.uses[1]), instruction.defs.front());
            if (instruction.opcode == Opcode::IndexedAddress &&
                instruction.operands.size() == 3 && instruction.defs.size() == 1 &&
                instruction.defs.front().kind ==
                    machine::RegisterKind::Virtual) {
                addresses.emplace(instruction.defs.front().id,
                                  IndexedAddress{block.id, index, instruction});
            }
        }
    }
    for (auto& block : current_.blocks) {
        std::unordered_map<std::uint32_t, std::size_t> definitions;
        for (std::size_t index = 0;
             index < block.instructions.size(); ++index) {
            for (const auto& definition : block.instructions[index].defs) {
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
            const auto opcode = folded_opcode(consumer.opcode);
            const bool store =
                consumer.opcode == Opcode::PointerStore ||
                consumer.opcode == Opcode::FpointerStore ||
                consumer.opcode == Opcode::VpointerStore;
            // An access at a displacement from the address keeps it.
            const bool displaced =
                consumer.operands.size() == (store ? 3U : 2U);
            const auto* displacement = displaced
                ? std::get_if<machine::ImmediateOperand>(
                      &consumer.operands.back())
                : nullptr;
            if (opcode.empty() || consumer.uses.empty() ||
                (consumer.operands.size() != (store ? 2U : 1U) &&
                 !displacement) ||
                (!store && consumer.defs.size() != 1) ||
                (store && (!consumer.defs.empty() ||
                           consumer.uses.size() != 2)) ||
                consumer.uses.front().kind !=
                    machine::RegisterKind::Virtual) {
                continue;
            }
            const auto address_id = consumer.uses.front().id;
            const auto found = addresses.find(address_id);
            if (found == addresses.end()) continue;
            if (keep.contains(address_id)) continue;
            const auto& address = found->second.instruction;
            if (address.uses.size() != 2 ||
                address.operands.size() != 3 || address.patch ||
                address.has_side_effects) {
                continue;
            }
            const auto* scale =
                std::get_if<machine::ImmediateOperand>(
                    &address.operands.back());
            const auto transported_mode = store
                ? consumer.uses[1].mode
                : consumer.defs.front().mode;
            const bool vector_store =
                consumer.opcode == Opcode::VpointerStore;
            const bool element_scale = scale &&
                (vector_store ||
                 scale->value == mode_bytes(transported_mode));
            const bool encodable = scale && scale->high == 0 &&
                (scale->value == 1 || scale->value == 2 ||
                 scale->value == 4 || scale->value == 8);
            if (!scale || (!element_scale && !encodable) ||
                (displacement && !encodable)) {
                continue;
            }
            // Other scales and displacements are explicit operands.
            const bool explicit_form = displacement || !element_scale;
            const machine::Operand offset = displacement
                ? machine::Operand{*displacement}
                : machine::Operand{machine::ImmediateOperand{
                      0, 0, machine::i64, true}};
            consumer.opcode = opcode;
            // The fused memory operation still materializes spilled
            // address components through the address emitter's scratch.
            consumer.clobbers.insert(consumer.clobbers.end(),
                address.clobbers.begin(), address.clobbers.end());
            if (opcode == Opcode::IndexedStore) {
                // Integer stores reload a spilled value through R10
                // (R10:R11 for i128). These effects also participate in
                // preservation under a custom ABI's clobber contract.
                append_fixed_clobber(consumer, "r10", machine::i64);
                if (transported_mode.bits > 64)
                    append_fixed_clobber(consumer, "r11", machine::i64);
            }
            if (store) {
                const auto source = consumer.uses[1];
                consumer.uses = {
                    address.uses[0], address.uses[1], source};
                consumer.operands = {
                    address.operands[0], address.operands[1],
                    machine::RegisterOperand{source},
                    address.operands[2]};
                if (explicit_form) consumer.operands.push_back(offset);
            } else {
                consumer.uses = address.uses;
                consumer.operands.assign(address.operands.begin(),
                                         address.operands.begin() + 2);
                if (explicit_form) {
                    consumer.operands.push_back(address.operands[2]);
                    consumer.operands.push_back(offset);
                }
            }
            // Once every local use folded, the address no longer
            // needs its base. Drop it before checking whether all
            // accesses can absorb a common displacement.
            if (found->second.block == block.id &&
                (options_.optimize_for == OptimizationGoal::Speed ?
                 --uses[address_id] == 0 : uses[address_id] == 1)) {
                removed.insert(found->second.index);
            }
        }
        for (std::size_t index = 0;
             index < block.instructions.size(); ++index) {
            auto& consumer = block.instructions[index];
            const bool indexed_load =
                consumer.opcode == Opcode::IndexedLoad ||
                consumer.opcode == Opcode::FindexedLoad ||
                consumer.opcode == Opcode::VindexedLoad;
            const bool indexed_store =
                consumer.opcode == Opcode::IndexedStore ||
                consumer.opcode == Opcode::FindexedStore ||
                consumer.opcode == Opcode::VindexedStore;
            if ((!indexed_load && !indexed_store) ||
                (indexed_load &&
                 (consumer.defs.size() != 1 ||
                  consumer.uses.size() < 2 ||
                  consumer.operands.size() < 2 || consumer.operands.size() > 4)) ||
                (indexed_store &&
                 (!consumer.defs.empty() ||
                  consumer.uses.size() != 3 ||
                  consumer.operands.size() < 4 || consumer.operands.size() > 5)) ||
                consumer.uses[1].kind !=
                    machine::RegisterKind::Virtual) {
                continue;
            }
            // Each memory operand can absorb the same shifted index,
            // including after folding a lane displacement.
            const auto fold_scale = [&] {
                const auto found = definitions.find(consumer.uses[1].id);
                if (found == definitions.end() || found->second >= index) return;
                const auto& shift = block.instructions[found->second];
                if (shift.opcode != Opcode::ShlImm || shift.uses.size() != 1 ||
                    shift.operands.size() != 2 || shift.uses[0].mode.bits != 64 ||
                    shift.patch || shift.has_side_effects) return;
                const auto* amount = std::get_if<machine::ImmediateOperand>(&shift.operands[1]);
                if (!amount || amount->high || amount->value > 3) return;
                const unsigned slot = indexed_store ? 3 : 2;
                auto scale = mode_bytes(indexed_store ? consumer.uses[2].mode : consumer.defs[0].mode);
                if (consumer.operands.size() > slot) {
                    const auto* old = std::get_if<machine::ImmediateOperand>(&consumer.operands[slot]);
                    if (!old || old->high || old->value > 8) return;
                    scale = static_cast<unsigned>(old->value);
                }
                scale <<= amount->value;
                if (!std::has_single_bit(scale) || scale > 8) return;
                consumer.uses[1] = shift.uses[0];
                consumer.operands[1] = shift.operands[0];
                if (consumer.operands.size() == slot) consumer.operands.emplace_back();
                consumer.operands[slot] = immediate_operand(scale, 0, machine::i64);
            };
            fold_scale();
            const auto index_id = consumer.uses[1].id;
            const auto found = definitions.find(index_id);
            if (found == definitions.end() || found->second >= index ||
                removed.contains(found->second)) {
                continue;
            }
            const auto& additive = block.instructions[found->second];
            if (additive.opcode == Opcode::Add && uses[index_id] == 1 && !additive.patch &&
                additive.uses.size() == 2 && wide(additive.uses[0]) && wide(additive.uses[1]) &&
                wide(consumer.uses[0]) && wide(consumer.uses[1]) &&
                consumer.opcode == Opcode::IndexedLoad && consumer.operands.size() == 2 &&
                consumer.defs.front().mode == machine::i8 && !consumer.patch) {
                for (unsigned i : {0U, 1U}) {
                    const auto sum = sums.find(sum_key(consumer.uses[0], additive.uses[i]));
                    if (sum == sums.end()) continue;
                    if (!live) live = native::virtual_liveness(current_, phi_instruction);
                    const auto& ranges = live->blocks[live->index(block.id)];
                    if (!ranges.in.contains(sum->second.id) || !ranges.out.contains(sum->second.id)) continue;
                    consumer.uses = {sum->second, additive.uses[1 - i]};
                    consumer.operands = {register_operand(consumer.uses[0]), register_operand(consumer.uses[1])};
                    break;
                }
                continue;
            }
            if ((additive.opcode != Opcode::AddImm &&
                 additive.opcode != Opcode::SubImm) ||
                additive.uses.size() != 1 ||
                additive.operands.size() < 2) {
                continue;
            }
            const auto* explicit_scale = indexed_store
                ? std::get_if<machine::ImmediateOperand>(
                      &consumer.operands[3])
                : consumer.operands.size() >= 3
                    ? std::get_if<machine::ImmediateOperand>(
                          &consumer.operands[2])
                    : nullptr;
            const auto transported_mode = indexed_store
                ? consumer.uses[2].mode
                : consumer.defs.front().mode;
            const machine::ImmediateOperand implicit_scale{
                mode_bytes(transported_mode), 0,
                machine::i64, false};
            const auto* scale = explicit_scale
                ? explicit_scale : &implicit_scale;
            const auto* immediate =
                std::get_if<machine::ImmediateOperand>(
                    &additive.operands[1]);
            if (!scale || scale->value == 0 || !immediate ||
                immediate->high != 0 ||
                scale->value > static_cast<std::uint64_t>(
                                   std::numeric_limits<std::int32_t>::max())) {
                continue;
            }
            const __int128_t elements = static_cast<std::int64_t>(immediate->value);
            auto displacement = (additive.opcode == Opcode::SubImm ? -elements : elements) *
                                static_cast<__int128_t>(scale->value);
            // A fused address can already have a displacement,
            // including an explicit zero for a non-natural scale.
            const auto slot = indexed_store ? 4U : 3U;
            if (consumer.operands.size() > slot) {
                const auto* offset = std::get_if<machine::ImmediateOperand>(&consumer.operands[slot]);
                if (!offset || offset->high) continue;
                displacement += static_cast<std::int64_t>(offset->value);
                // Repeating a four-byte displacement across several
                // lanes can cost more than a shared base adjustment.
                if (displacement < -128 || displacement > 127) continue;
            }
            if (displacement > std::numeric_limits<std::int32_t>::max() ||
                displacement < std::numeric_limits<std::int32_t>::min()) {
                continue;
            }
            consumer.uses[1] = additive.uses.front();
            consumer.operands[1] = additive.operands.front();
            if (!explicit_scale) {
                consumer.operands.push_back(implicit_scale);
            }
            if (consumer.operands.size() > slot) consumer.operands.pop_back();
            consumer.operands.push_back(machine::ImmediateOperand{
                static_cast<std::uint64_t>(static_cast<std::int64_t>(displacement)), 0,
                machine::i64, true});
            fold_scale();
            // The same index+constant commonly feeds a paired load and
            // store in a vector map loop. Fold it independently into
            // every legal memory operand; the later dead-value pass
            // removes the additive only when no non-address use remains.
        }
        if (!removed.empty()) {
            std::vector<machine::Instruction> compact;
            compact.reserve(block.instructions.size() - removed.size());
            for (std::size_t index = 0;
                 index < block.instructions.size(); ++index) {
                if (!removed.contains(index)) {
                    compact.push_back(std::move(
                        block.instructions[index]));
                }
            }
            block.instructions = std::move(compact);
        }
    }
    fold_indexed_base_offsets(keep);
    if (options_.optimize_for != OptimizationGoal::Speed) fold_address_index_offsets();
    if (optimizing_for_size(options_) && allocates_registers() && current_.labels.empty() &&
        !hir_.function(current_.source).naked) group_far_offsets();
}

// The constant part of a formed address's index becomes LEA's displacement.
// With three parts LEA is shorter than two instructions, but no faster on
// several processors.
void MachineLowerer::fold_address_index_offsets() {
    std::unordered_map<std::uint32_t, std::pair<machine::Register, __int128_t>> sums;
    for (const auto& block : current_.blocks) {
        for (const auto& add : block.instructions) {
            if ((add.opcode != Opcode::AddImm && add.opcode != Opcode::SubImm) || add.patch ||
                add.defs.size() != 1 || add.uses.size() != 1 || add.operands.size() != 2 ||
                add.defs[0].kind != machine::RegisterKind::Virtual || add.defs[0].mode != machine::i64 ||
                add.uses[0].mode != machine::i64) continue;
            const auto* literal = std::get_if<machine::ImmediateOperand>(&add.operands[1]);
            if (!literal) continue;
            const __int128_t bytes = static_cast<std::int64_t>(literal->value);
            sums[add.defs[0].id] = {add.uses[0], add.opcode == Opcode::SubImm ? -bytes : bytes};
        }
    }
    if (sums.empty()) return;
    for (auto& block : current_.blocks) {
        for (auto& address : block.instructions) {
            if (address.opcode != Opcode::IndexedAddress || address.patch || address.uses.size() != 2 ||
                address.operands.size() != 3 || address.uses[1].kind != machine::RegisterKind::Virtual) continue;
            const auto sum = sums.find(address.uses[1].id);
            const auto* scale = std::get_if<machine::ImmediateOperand>(&address.operands[2]);
            if (sum == sums.end() || !scale || !std::has_single_bit(scale->value) || scale->value > 8) continue;
            const auto [index, elements] = sum->second;
            const auto bytes = elements * static_cast<__int128_t>(scale->value);
            if (bytes < std::numeric_limits<std::int32_t>::min() ||
                bytes > std::numeric_limits<std::int32_t>::max()) continue;
            address.uses[1] = index;
            address.operands[1] = register_operand(index);
            address.operands.push_back(immediate_operand(
                static_cast<std::uint64_t>(static_cast<std::int64_t>(bytes)), 0, machine::i64));
        }
    }
}

// `base + constant`, such as the address of an array member, joins the
// displacements of the indexed accesses it is the base of when nothing
// else uses it and the longer displacements take no more bytes than its
// own instruction.
void MachineLowerer::fold_indexed_base_offsets(const native::DenseSet& keep) {
    struct Offset {
        machine::Register base;
        std::int64_t bytes{};
        unsigned uses{};
        std::vector<machine::Instruction*> accesses;
    };
    std::unordered_map<std::uint32_t, Offset> offsets;
    for (auto& block : current_.blocks) {
        for (const auto& add : block.instructions) {
            if (add.opcode != Opcode::AddImm || add.patch || add.defs.size() != 1 || add.uses.size() != 1 ||
                add.operands.size() != 2 || add.defs[0].kind != machine::RegisterKind::Virtual ||
                add.defs[0].mode != machine::i64 || add.uses[0].mode != machine::i64 ||
                keep.contains(add.defs[0].id)) continue;
            const auto* bytes = std::get_if<machine::ImmediateOperand>(&add.operands[1]);
            if (bytes) offsets[add.defs[0].id] = {add.uses[0], static_cast<std::int64_t>(bytes->value), 0, {}};
        }
    }
    if (offsets.empty()) return;
    const auto store = [](const machine::Instruction& access) {
        return access.opcode == Opcode::IndexedStore || access.opcode == Opcode::FindexedStore ||
               access.opcode == Opcode::VindexedStore;
    };
    const auto load = [](const machine::Instruction& access) {
        return access.opcode == Opcode::IndexedLoad || access.opcode == Opcode::FindexedLoad ||
               access.opcode == Opcode::VindexedLoad;
    };
    // An access's scale follows its registers, and its displacement the scale.
    const auto displacement = [&](const machine::Instruction& access) -> std::int64_t {
        const std::size_t slot = store(access) ? 4 : 3;
        return access.operands.size() <= slot ? 0
            : static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(access.operands[slot]).value);
    };
    for (auto& block : current_.blocks) {
        for (auto& access : block.instructions) {
            for (std::size_t use = 0; use < access.uses.size(); ++use) {
                if (access.uses[use].kind != machine::RegisterKind::Virtual) continue;
                const auto found = offsets.find(access.uses[use].id);
                if (found == offsets.end()) continue;
                ++found->second.uses;
                if (use == 0 && !access.patch && (store(access) || (load(access) && access.defs.size() == 1)))
                    found->second.accesses.push_back(&access);
            }
        }
    }
    const auto encoded = [](std::int64_t bytes) {
        return bytes == 0 ? 0 : bytes >= -128 && bytes <= 127 ? 1 : 4;
    };
    for (auto& [id, offset] : offsets) {
        if (offset.accesses.empty() || offset.uses != offset.accesses.size()) continue;
        int growth = -3 - encoded(offset.bytes);
        bool fits = true;
        for (const auto* access : offset.accesses) {
            const auto old = displacement(*access);
            fits &= std::in_range<std::int32_t>(old + offset.bytes);
            growth += encoded(old + offset.bytes) - encoded(old);
        }
        if (!fits || growth > 0) continue;
        for (auto* access : offset.accesses) {
            const auto sum = displacement(*access) + offset.bytes;
            const std::size_t scale = store(*access) ? 3 : 2;
            access->uses[0] = offset.base;
            access->operands[0] = machine::RegisterOperand{offset.base};
            if (access->operands.size() == scale)
                access->operands.push_back(immediate_operand(mode_bytes(access->defs[0].mode), 0, machine::i64));
            access->operands.resize(scale + 1);
            access->operands.push_back(
                machine::ImmediateOperand{static_cast<std::uint64_t>(sum), 0, machine::i64, true});
        }
    }
}

} // namespace cross::x86_64
