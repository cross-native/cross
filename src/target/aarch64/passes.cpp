// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/passes.hpp"

#include "backend/native/machine_pass.hpp"
#include "backend/native/machine_transform.hpp"
#include "common/options.hpp"
#include "target/aarch64/machine.hpp"

#include <algorithm>
#include <bit>
#include <unordered_map>
#include <unordered_set>

namespace cross::aarch64 {
namespace {

using machine::Instruction;
using machine::Register;

enum class Pass : std::uint16_t {
    PropagateCopies,
    EliminateRedundantExtensions,
    EliminateRedundantExpressions,
    EliminateRedundantLoads,
    EliminateDeadDefinitions,
    HoistLoopConstants,
};

bool virtual_register(const Register& value) {
    return value.kind == machine::RegisterKind::Virtual;
}

bool reads_flags(const Instruction& instruction) {
    return std::any_of(instruction.uses.begin(), instruction.uses.end(), [](const Register& use) {
        return use.kind == machine::RegisterKind::Physical && use.id == flags;
    });
}

// A register-to-register copy without memory or other effects.
bool plain_copy(const Instruction& instruction) {
    return instruction.kind == machine::InstructionKind::Copy && instruction.defs.size() == 1 &&
           instruction.uses.size() == 1 && instruction.operands.empty() && !instruction.may_load &&
           !instruction.may_store && !instruction.has_side_effects;
}

// Uses of a copy's result read its source instead when both are virtual
// registers of one class, each defined once, and of one width or both of
// at most 32 bits: a w register is what such readers see, and a narrow
// reader ignores the bits above its width, while a wider one reads what an
// extension that became the copy left there. A PHI's inputs keep its width,
// and a copy that something still reads stays.
bool propagate_copies(machine::Function& function) {
    std::vector<unsigned> definitions(function.virtual_registers.size());
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& def : instruction.defs) {
                if (virtual_register(def)) ++definitions[def.id];
            }
        }
    }
    std::unordered_map<std::uint32_t, Register> replacements;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (!plain_copy(instruction)) continue;
            const auto to = instruction.defs.front();
            const auto from = instruction.uses.front();
            if (!virtual_register(to) || !virtual_register(from) || definitions[to.id] != 1 ||
                definitions[from.id] != 1 ||
                function.virtual_register_classes[to.id] != function.virtual_register_classes[from.id]) {
                continue;
            }
            const bool words = function.virtual_register_classes[to.id] == machine::VirtualRegisterClass::Integer &&
                               to.mode.bits <= 32 && from.mode.bits <= 32;
            if (to.mode == from.mode || words) replacements.emplace(to.id, from);
        }
    }
    if (replacements.empty()) return false;
    const auto resolve = [&](Register value, bool same_width) {
        for (std::size_t step = 0; virtual_register(value) && step <= replacements.size(); ++step) {
            const auto found = replacements.find(value.id);
            if (found == replacements.end() || (same_width && found->second.mode != value.mode)) break;
            value = found->second;
        }
        return value;
    };
    std::vector<bool> read(function.virtual_registers.size());
    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            const bool phi = instruction.opcode == Opcode::Phi;
            for (auto& use : instruction.uses) {
                const auto resolved = resolve(use, phi);
                changed = changed || resolved != use;
                use = resolved;
            }
            for (auto& live : instruction.live_across_call) live = resolve(live, false);
            for (auto& operand : instruction.operands) {
                if (auto* reg = std::get_if<machine::RegisterOperand>(&operand)) {
                    reg->value = resolve(reg->value, phi);
                }
            }
            for (const auto* registers : {&instruction.uses, &instruction.live_across_call}) {
                for (const auto& use : *registers) {
                    if (virtual_register(use)) read[use.id] = true;
                }
            }
        }
    }
    for (auto& block : function.blocks) {
        changed = std::erase_if(block.instructions, [&](const Instruction& instruction) {
            if (!plain_copy(instruction)) return false;
            const auto to = instruction.defs.front();
            return virtual_register(to) && replacements.contains(to.id) && !read[to.id];
        }) != 0 || changed;
    }
    return changed;
}

// Operations and copies whose virtual results nothing reads.
bool eliminate_dead_definitions(machine::Function& function) {
    bool any = false;
    for (bool changed = true; changed;) {
        changed = false;
        std::vector<unsigned> uses(function.virtual_registers.size());
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                for (const auto* registers : {&instruction.uses, &instruction.live_across_call}) {
                    for (const auto& use : *registers) {
                        if (virtual_register(use)) ++uses[use.id];
                    }
                }
            }
        }
        for (auto& block : function.blocks) {
            const auto before = block.instructions.size();
            std::erase_if(block.instructions, [&](const Instruction& instruction) {
                const bool removable =
                    (instruction.kind == machine::InstructionKind::Target || plain_copy(instruction)) &&
                    !instruction.may_load && !instruction.may_store && !instruction.has_side_effects &&
                    !instruction.patch && !instruction.defs.empty();
                return removable &&
                       std::all_of(instruction.defs.begin(), instruction.defs.end(), [&](const Register& def) {
                           return virtual_register(def) && uses[def.id] == 0;
                       });
            });
            changed = changed || block.instructions.size() != before;
        }
        any = any || changed;
    }
    return any;
}

// What a virtual register's 64 bits are known to hold: zeros from bit
// `zero` up, and for `sign` up to 32, copies of bit sign - 1 up to bit 31
// with zeros above; 64 knows nothing. A write of a w register clears bits
// 32-63. A register narrower than 32 bits that returns from its spill home
// is zero-extended from its width, so only its zeros are known.
struct KnownBits {
    unsigned zero{64};
    unsigned sign{64};
};

constexpr unsigned bit_width(std::uint64_t value) {
    return static_cast<unsigned>(std::bit_width(value));
}

// The bits that `instruction` leaves in its result, from what its operands
// hold.
KnownBits known_result(const Instruction& instruction, const std::vector<KnownBits>& known) {
    const auto source = [&](std::size_t index) -> KnownBits {
        if (index >= instruction.uses.size() || !virtual_register(instruction.uses[index])) return {};
        return known[instruction.uses[index].id];
    };
    const auto immediate = [&](std::size_t index) {
        return std::get<machine::ImmediateOperand>(instruction.operands[index]).value;
    };
    // A nonnegative value of fewer than 32 bits is its own sign extension.
    const auto unsigned_value = [](unsigned zero) { return KnownBits{zero, zero < 32U ? zero + 1U : 64U}; };
    const bool word = instruction.defs.front().mode.bits <= 32;
    if (instruction.kind == machine::InstructionKind::Copy) {
        return plain_copy(instruction) ? source(0) : KnownBits{};
    }
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::Phi: {
        KnownBits result{0, 1};
        for (std::size_t index = 0; index < instruction.uses.size(); ++index) {
            const auto incoming = source(index);
            result.zero = std::max(result.zero, incoming.zero);
            result.sign = std::max(result.sign, incoming.sign);
        }
        return result;
    }
    case Opcode::MovImmediate: {
        const auto value = immediate(0);
        if (!word) return {bit_width(value), 64};
        const auto low = value & 0xffffffffU;
        // The fewest bits whose sign extension to 32 bits gives the value.
        const auto extended = [&](unsigned bits) {
            const auto sign = std::uint64_t{1} << (bits - 1U);
            return (((low & ((sign << 1U) - 1U)) ^ sign) - sign) & 0xffffffffU;
        };
        unsigned sign = 1;
        while (sign < 32 && extended(sign) != low) ++sign;
        return {bit_width(low), sign};
    }
    case Opcode::LoadU8:
    case Opcode::Uxtb: return unsigned_value(8);
    case Opcode::LoadU16:
    case Opcode::Uxth: return unsigned_value(16);
    case Opcode::Uxtw: return {32, 64};
    case Opcode::Cset: return unsigned_value(1);
    case Opcode::Clz: return unsigned_value(7);
    case Opcode::Ubfx: return unsigned_value(static_cast<unsigned>(immediate(2)));
    case Opcode::LoadS8:
    case Opcode::Sxtb: return word ? KnownBits{32, 8} : KnownBits{};
    case Opcode::LoadS16:
    case Opcode::Sxth: return word ? KnownBits{32, 16} : KnownBits{};
    case Opcode::Csetm: return word ? KnownBits{32, 1} : KnownBits{};
    case Opcode::AndImmediate: {
        const auto mask = immediate(1) & (word ? 0xffffffffU : ~std::uint64_t{0});
        return unsigned_value(std::min(bit_width(mask), source(0).zero));
    }
    case Opcode::LsrImmediate: {
        const auto amount = static_cast<unsigned>(immediate(1));
        const auto zero = std::min(source(0).zero, word ? 32U : 64U);
        return unsigned_value(zero > amount ? zero - amount : 0U);
    }
    default: return word ? KnownBits{32, 64} : KnownBits{};
    }
}

// Extensions and masks of values that already hold their result become
// copies (-fmachine-combine): a load's zero or sign extension, a loop
// index that w registers compute, and a masked field.
bool eliminate_redundant_extensions(machine::Function& function) {
    std::vector<KnownBits> known(function.virtual_registers.size());
    const auto integer = [&](const Register& value) {
        return virtual_register(value) &&
               function.virtual_register_classes[value.id] == machine::VirtualRegisterClass::Integer;
    };
    // PHIs start knowing everything and only lose what their inputs lack.
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode == Opcode::Phi && integer(instruction.defs.front())) {
                known[instruction.defs.front().id] = {0, 1};
            }
        }
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                if (instruction.defs.size() != 1 || !integer(instruction.defs.front()) ||
                    (instruction.kind != machine::InstructionKind::Target &&
                     instruction.kind != machine::InstructionKind::Copy)) {
                    continue;
                }
                auto result = known_result(instruction, known);
                if (instruction.defs.front().mode.bits < 32) {
                    result.sign = result.zero < instruction.defs.front().mode.bits ? result.zero + 1U : 64U;
                }
                auto& current = known[instruction.defs.front().id];
                if (result.zero != current.zero || result.sign != current.sign) {
                    current = result;
                    changed = true;
                }
            }
        }
    }
    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.kind != machine::InstructionKind::Target || instruction.defs.size() != 1 ||
                instruction.uses.size() != 1 || !integer(instruction.uses.front()) ||
                !integer(instruction.defs.front())) {
                continue;
            }
            const auto from = known[instruction.uses.front().id];
            const bool word = instruction.defs.front().mode.bits <= 32;
            bool redundant = false;
            switch (decode_opcode(instruction.opcode)) {
            case Opcode::Uxtb: redundant = from.zero <= 8; break;
            case Opcode::Uxth: redundant = from.zero <= 16; break;
            case Opcode::Uxtw: redundant = from.zero <= 32; break;
            case Opcode::Sxtb: redundant = from.zero <= 7 || (word && from.sign <= 8); break;
            case Opcode::Sxth: redundant = from.zero <= 15 || (word && from.sign <= 16); break;
            case Opcode::Sxtw: redundant = from.zero <= 31; break;
            case Opcode::AndImmediate: {
                const auto mask = std::get<machine::ImmediateOperand>(instruction.operands[1]).value &
                                  (word ? 0xffffffffU : ~std::uint64_t{0});
                redundant = (mask & (mask + 1U)) == 0 && from.zero <= bit_width(mask);
                break;
            }
            default: break;
            }
            if (!redundant) continue;
            Instruction copy;
            copy.kind = machine::InstructionKind::Copy;
            copy.location = instruction.location;
            copy.inline_site = instruction.inline_site;
            copy.defs = instruction.defs;
            copy.uses = instruction.uses;
            instruction = std::move(copy);
            changed = true;
        }
    }
    return changed;
}

// Pure operations that read no flags: the flags an equal operation reads
// may differ.
bool redundant_candidate(const Instruction& instruction) {
    const auto opcode = decode_opcode(instruction.opcode);
    return opcode != Opcode::Phi && opcode != Opcode::AtomicRmw && instruction.clobbers.empty() &&
           !reads_flags(instruction);
}

bool plain_load(const Instruction& instruction) {
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::LoadU8:
    case Opcode::LoadS8:
    case Opcode::LoadU16:
    case Opcode::LoadS16:
    case Opcode::Load32:
    case Opcode::LoadS32:
    case Opcode::Load64:
    case Opcode::LoadGot: return instruction.clobbers.empty();
    default: return false;
    }
}

bool hoist_constants(machine::Function& function, std::pair<unsigned, unsigned> colors) {
    native::LoopConstantPolicy policy;
    policy.is_constant = [](const Instruction& instruction) {
        switch (decode_opcode(instruction.opcode)) {
        case Opcode::MovImmediate:
        case Opcode::FmovImmediate:
        case Opcode::Adrp:
        case Opcode::AdrpGot:
        case Opcode::Adr: return true;
        default: return false;
        }
    };
    policy.is_phi = [](const Instruction& instruction) { return instruction.opcode == Opcode::Phi; };
    policy.bank = [&](const Register& value) -> std::optional<unsigned> {
        if (!virtual_register(value) || value.id >= function.virtual_register_classes.size()) {
            return std::nullopt;
        }
        return function.virtual_register_classes[value.id] == machine::VirtualRegisterClass::Floating
                   ? 1U
                   : 0U;
    };
    // Headroom for PHI interference and parallel-copy scratch.
    policy.capacity = {colors.first > 3U ? colors.first - 3U : 0U,
                       colors.second > 2U ? colors.second - 2U : 0U};
    policy.colors = {colors.first, colors.second};
    return native::hoist_loop_constants(function, policy);
}

// Blocks that hold only an unconditional branch, as edges whose PHI copies
// vanished leave them, are bypassed: their predecessors branch to where they
// jump, and the remaining blocks are numbered densely in their order. A
// block that a source-visible label or a block address names stays.
bool thread_jumps(machine::Function& function) {
    const auto count = function.blocks.size();
    std::uint32_t limit = 0;
    for (const auto& block : function.blocks) limit = std::max(limit, block.id.value + 1U);
    std::vector<bool> named(limit);
    for (const auto& label : function.labels) named[label.block.value] = true;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.kind != machine::InstructionKind::Target) continue;
            for (const auto& operand : instruction.operands) {
                if (const auto* target = std::get_if<machine::BlockOperand>(&operand)) {
                    named[target->target.value] = true;
                }
            }
        }
    }
    std::vector<std::optional<std::uint32_t>> forward(limit);
    bool any = false;
    for (const auto& block : function.blocks) {
        if (block.id == function.entry || block.instructions.size() != 1 ||
            block.instructions.front().kind != machine::InstructionKind::Branch ||
            named[block.id.value]) {
            continue;
        }
        const auto target = std::get<machine::BlockOperand>(block.instructions.front().operands.front()).target;
        if (target == block.id) continue;
        forward[block.id.value] = target.value;
        any = true;
    }
    // The layout passes index blocks by id.
    bool dense = true;
    for (std::size_t index = 0; index < count; ++index) dense = dense && function.blocks[index].id.value == index;
    if (!any && dense) return false;
    // A cycle of jumps keeps its blocks.
    const auto resolve = [&](std::uint32_t id) {
        auto current = id;
        for (std::size_t step = 0; step <= count; ++step) {
            if (current >= limit || !forward[current]) return current;
            current = *forward[current];
        }
        return id;
    };
    std::vector<bool> removed(limit);
    for (std::uint32_t id = 0; id < limit; ++id) {
        removed[id] = forward[id].has_value() && resolve(id) != id;
    }
    std::vector<std::uint32_t> renumbered(limit);
    std::uint32_t next = 0;
    for (const auto& block : function.blocks) {
        if (!removed[block.id.value]) renumbered[block.id.value] = next++;
    }
    const auto rename = [&](machine::BlockId id) { return machine::BlockId{renumbered[resolve(id.value)]}; };
    std::vector<machine::Block> blocks;
    blocks.reserve(next);
    for (auto& block : function.blocks) {
        if (removed[block.id.value]) continue;
        block.id = rename(block.id);
        for (auto& successor : block.successors) successor = rename(successor);
        block.predecessors.clear();
        for (auto& instruction : block.instructions) {
            for (auto& operand : instruction.operands) {
                if (auto* target = std::get_if<machine::BlockOperand>(&operand)) {
                    target->target = rename(target->target);
                }
            }
        }
        blocks.push_back(std::move(block));
    }
    for (const auto& block : blocks) {
        for (const auto successor : block.successors) {
            blocks[successor.value].predecessors.push_back(block.id);
        }
    }
    std::vector<machine::BlockId> layout;
    for (const auto id : function.layout) {
        if (!removed[id.value]) layout.push_back(rename(id));
    }
    for (auto& label : function.labels) label.block = rename(label.block);
    function.entry = rename(function.entry);
    if (function.frame.prologue_block) function.frame.prologue_block = rename(*function.frame.prologue_block);
    function.blocks = std::move(blocks);
    function.layout = std::move(layout);
    return true;
}

bool flag_comparison(const Instruction& instruction) {
    if (instruction.kind != machine::InstructionKind::Target || instruction.defs.size() != 1 ||
        instruction.defs.front().kind != machine::RegisterKind::Physical ||
        instruction.defs.front().id != flags || !instruction.clobbers.empty()) {
        return false;
    }
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::Cmp:
    case Opcode::CmpImmediate:
    case Opcode::Cmn:
    case Opcode::CmnImmediate:
    case Opcode::Tst:
    case Opcode::TstImmediate:
    case Opcode::Fcmp:
    case Opcode::FcmpZero:
    case Opcode::Fcmpe:
    case Opcode::FcmpeZero: return true;
    default: return false;
    }
}

// A jump to a block that only compares and branches takes a copy of that
// test where the copy can fall through to one of its targets, as the jump
// into a loop whose test the layout put at its bottom: the copy is one
// instruction longer and runs one fewer.
bool duplicate_tests(machine::Function& function) {
    bool changed = false;
    for (std::size_t index = 0; index + 1 < function.layout.size(); ++index) {
        auto& from = function.blocks[function.layout[index].value];
        if (from.instructions.empty() || from.instructions.back().kind != machine::InstructionKind::Branch) {
            continue;
        }
        const auto tested_id = std::get<machine::BlockOperand>(from.instructions.back().operands.front()).target;
        const auto& tested = function.blocks[tested_id.value];
        if (tested_id == from.id || tested.instructions.empty() || tested.instructions.size() > 2 ||
            tested.instructions.back().kind != machine::InstructionKind::ConditionalBranch ||
            !std::all_of(tested.instructions.begin(), tested.instructions.end() - 1, flag_comparison)) {
            continue;
        }
        const auto next = function.layout[index + 1];
        const auto& targets = tested.successors;
        if (targets.size() != 2 || targets[0] == targets[1] ||
            std::find(targets.begin(), targets.end(), next) == targets.end() ||
            std::find(targets.begin(), targets.end(), tested_id) != targets.end()) {
            continue;
        }
        from.instructions.pop_back();
        from.instructions.insert(from.instructions.end(), tested.instructions.begin(), tested.instructions.end());
        from.successors = targets;
        auto& predecessors = function.blocks[tested_id.value].predecessors;
        if (const auto found = std::find(predecessors.begin(), predecessors.end(), from.id);
            found != predecessors.end()) {
            predecessors.erase(found);
        }
        for (const auto target : targets) function.blocks[target.value].predecessors.push_back(from.id);
        changed = true;
    }
    return changed;
}

using Stage = native::MachineStage;
constexpr native::MachinePassInfo pass_infos[] = {
    {Pass::PropagateCopies, Stage::Canonicalization, "propagate-copies"},
    {Pass::EliminateRedundantExtensions, Stage::InstructionCombining, "eliminate-redundant-extensions"},
    {Pass::EliminateRedundantExpressions, Stage::Canonicalization, "eliminate-redundant-expressions"},
    {Pass::EliminateRedundantLoads, Stage::Canonicalization, "eliminate-redundant-loads"},
    {Pass::EliminateDeadDefinitions, Stage::Canonicalization, "eliminate-dead-machine-values"},
    {Pass::HoistLoopConstants, Stage::InstructionCombining, "hoist-loop-constants"},
};

} // namespace

std::span<const native::MachinePassInfo> selected_passes() { return pass_infos; }

void optimize_selected(machine::Function& function, const CompilerOptions& options,
                       std::pair<unsigned, unsigned> colors,
                       const native::MachinePassObserver& observer) {
    native::MachineFunctionPassManager passes;
    passes.add(pass_infos[0], [&](machine::Function& target) {
        return options.cprop_registers && propagate_copies(target);
    });
    passes.add(pass_infos[1], [&](machine::Function& target) {
        if (!options.machine_combine || !eliminate_redundant_extensions(target)) return false;
        // An extension that became a copy of its own width propagates.
        if (options.cprop_registers) (void)propagate_copies(target);
        return true;
    });
    passes.add(pass_infos[2], [&](machine::Function& target) {
        if (!options.machine_cse) return false;
        // Merged operands make their users equal in turn.
        bool changed = false;
        for (int round = 0; round < 4; ++round) {
            if (!native::eliminate_redundant_expressions(target, redundant_candidate)) break;
            changed = true;
        }
        return changed;
    });
    passes.add(pass_infos[3], [&](machine::Function& target) {
        return options.machine_load_cse && native::eliminate_redundant_loads(target, plain_load);
    });
    passes.add(pass_infos[4], [&](machine::Function& target) {
        return options.machine_dce && eliminate_dead_definitions(target);
    });
    passes.add(pass_infos[5], [&](machine::Function& target) {
        return options.move_loop_invariants && options.register_allocation &&
               hoist_constants(target, colors);
    });
    (void)passes.run(function, observer);
}

void optimize_allocated(machine::Function& function, const CompilerOptions& options) {
    if (!options.reorder_blocks || !options.register_allocation) return;
    (void)thread_jumps(function);
    (void)native::schedule_block_layout(function, [&](machine::BlockId block) {
        return std::any_of(function.labels.begin(), function.labels.end(),
                           [&](const machine::Function::LocalLabel& label) { return label.block == block; });
    });
    if (options.optimize_for == OptimizationGoal::Speed) (void)duplicate_tests(function);
}

} // namespace cross::aarch64
