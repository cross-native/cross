// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/jump_tables.hpp"

#include "backend/native/jump_tables.hpp"
#include "common/options.hpp"
#include "target/aarch64/final_words.hpp"
#include "target/aarch64/instructions.hpp"
#include "target/aarch64/machine.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <optional>
#include <unordered_map>
#include <vector>

namespace cross::aarch64 {
namespace {

using machine::Register;

struct CompactTableForm {
    unsigned bytes;
    std::uint64_t reach;
    Instruction instruction;
    Opcode load;
};

// Entries count four-byte instructions from the first destination in layout.
// The word form instead uses a signed displacement from the dispatch.
constexpr unsigned displacement_shift = 2;
constexpr std::array compact_forms{
    CompactTableForm{1, 255U << displacement_shift, Instruction::Ldrb, Opcode::LoadU8},
    CompactTableForm{2, 65535U << displacement_shift, Instruction::Ldrh, Opcode::LoadU16},
};

bool use_compact_tables(const Subtarget& subtarget, const CompilerOptions& options) {
    return (options.optimize_for == OptimizationGoal::Size ||
            options.optimize_for == OptimizationGoal::MinimumSize) &&
           options.code_model != CodeModel::Large && !options.reorder_blocks_and_partition &&
           subtarget.object_format() == ObjectFormat::Elf;
}

constexpr std::uint64_t low_mask(unsigned bits) {
    return bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1U;
}

Register new_register(machine::Function& function, unsigned bits) {
    const machine::VirtualRegisterId id{
        static_cast<std::uint32_t>(function.virtual_registers.size())};
    const machine::IntegerMode mode{static_cast<std::uint16_t>(bits)};
    function.virtual_registers.push_back(mode);
    function.virtual_register_classes.push_back(machine::VirtualRegisterClass::Integer);
    function.virtual_register_assignments.push_back(std::nullopt);
    function.rematerialized_immediates.push_back(std::nullopt);
    return Register::virtual_register(id, mode);
}

} // namespace

// What a table costs against the tests it replaces. A test is cmp and
// b.eq. The dispatch uses cmp and b.hi, adrp and add for the table,
// ldrsw for the entry, add for the destination, and br. The load
// zero-extends a 32-bit index in its addressing mode.
native::JumpTableCosts jump_table_costs(const Subtarget& subtarget, const CompilerOptions& options) {
    const auto model = options.code_model;
    const bool compact = use_compact_tables(subtarget, options);
    const auto cost = [&](std::initializer_list<Instruction> instructions) {
        native::SequenceCost result;
        for (const auto instruction : instructions) {
            result.cycles += subtarget.latency(instruction);
            result.bytes += 4;
        }
        return result;
    };
    native::JumpTableCosts costs;
    costs.step = cost({Instruction::Cmp, Instruction::BEq});
    costs.range_check = cost({Instruction::Cmp, Instruction::BHi});
    costs.dispatch = cost({Instruction::Cmp, Instruction::BHi, Instruction::Adrp,
                           Instruction::Add, Instruction::Ldrsw, Instruction::Add, Instruction::Br});
    costs.rebase = cost({Instruction::Sub});
    costs.landing = cost({Instruction::B});
    if (model == CodeModel::Tiny)
        costs.dispatch = cost({Instruction::Cmp, Instruction::BHi, Instruction::Adr,
                               Instruction::Ldrsw, Instruction::Add, Instruction::Br});
    if (model == CodeModel::Large)
        costs.dispatch = cost({Instruction::Cmp, Instruction::BHi, Instruction::Movz,
                               Instruction::Movk, Instruction::Movk, Instruction::Movk, Instruction::Ldr,
                               Instruction::Br});
    costs.entry_bytes = model == CodeModel::Large ? 8 : 4;
    if (compact) {
        // Price halfwords before allocation. Final layout can use bytes,
        // or signed words when the destinations span more than halfwords.
        const auto& form = compact_forms.back();
        const auto table_address = model == CodeModel::Tiny
            ? cost({Instruction::Adr}) : cost({Instruction::Adrp, Instruction::Add});
        costs.dispatch = cost({Instruction::Cmp, Instruction::BHi, Instruction::Adr,
                               form.instruction, Instruction::Add, Instruction::Br});
        costs.dispatch.bytes += table_address.bytes;
        costs.dispatch.cycles += table_address.cycles;
        costs.entry_bytes = form.bytes;
        costs.duplicated_copy_bytes = cost({Instruction::Mov}).bytes;
    }
    costs.lookup = cost({Instruction::Adrp, Instruction::Add, Instruction::Ldr});
    if (model == CodeModel::Tiny) costs.lookup = cost({Instruction::Adr, Instruction::Ldr});
    if (model == CodeModel::Large)
        costs.lookup = cost({Instruction::Movz, Instruction::Movk, Instruction::Movk,
                             Instruction::Movk, Instruction::Ldr});
    costs.bit_test = cost({Instruction::Lsrv, Instruction::And});
    return costs;
}

namespace {

// What the search needs of a definition: its opcode, its immediates, and
// the width of its first register operand.
struct Definition {
    Opcode opcode{};
    std::vector<std::uint64_t> immediates;
    unsigned operand_bits{};
};

// A join can copy the original selector on several incoming edges while
// each of the other edges computes a different value. If the dispatch
// changes the allocation of the selector or its copy, the shared value
// may need a move and a branch on each of those incoming edges. Allow for
// that expansion when choosing a table under the minimum-size goal.
std::unordered_map<std::uint32_t, unsigned> repeated_phi_inputs(const machine::Function& function) {
    std::unordered_map<std::uint32_t, std::uint32_t> copies;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.kind == machine::InstructionKind::Copy && instruction.defs.size() == 1 &&
                instruction.uses.size() == 1 && instruction.defs[0].kind == machine::RegisterKind::Virtual &&
                instruction.uses[0].kind == machine::RegisterKind::Virtual) {
                copies.emplace(instruction.defs[0].id, instruction.uses[0].id);
            }
        }
    }
    std::unordered_map<std::uint32_t, unsigned> result;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode != Opcode::Phi) continue;
            std::unordered_map<std::uint32_t, unsigned> inputs;
            for (const auto use : instruction.uses) {
                if (use.kind != machine::RegisterKind::Virtual) continue;
                const auto source = copies.find(use.id);
                ++inputs[source == copies.end() ? use.id : source->second];
            }
            for (const auto& [id, count] : inputs) {
                if (count > 1 && inputs.size() > 1) result[id] = std::max(result[id], count);
            }
        }
    }
    return result;
}

machine::Instruction make(Opcode opcode, const machine::Instruction& near,
                          std::vector<machine::Operand> operands,
                          std::vector<Register> uses, std::optional<Register> definition) {
    machine::Instruction result;
    result.kind = machine::InstructionKind::Target;
    result.opcode = machine_opcode(opcode);
    result.location = near.location;
    result.inline_site = near.inline_site;
    result.operands = std::move(operands);
    result.uses = std::move(uses);
    if (definition) result.defs = {*definition};
    return result;
}

machine::Operand immediate(std::uint64_t value) {
    return machine::ImmediateOperand{value, 0, machine::i64, false};
}

// A table dispatch becomes, in its block, the subtraction of a nonzero
// base and the range check, cmp and b.hi to the fallback, and in a block
// of its own the table's address (adrp and add), the entry's load at the
// scaled index, the add that makes it the block's address, and br. A compact
// dispatch materializes a text anchor. An unchecked table dispatches
// in its own block.
void expand(machine::Function& function, const hir::Module& module, std::size_t block_index,
            std::size_t table_index, CodeModel model, bool compact) {
    const auto table = function.jump_tables[table_index];
    const auto dispatch = std::move(function.blocks[block_index].instructions.back());
    function.blocks[block_index].instructions.pop_back();
    const auto root = function.blocks[block_index].id;
    const auto selector = dispatch.uses.front();
    const auto bits = compact ? std::max<unsigned>(32, selector.mode.bits) : selector.mode.bits;
    std::vector<machine::Instruction> head;
    auto index = selector;
    if (table.base != 0) {
        const auto negated = (std::uint64_t{0} - table.base) & low_mask(bits);
        index = new_register(function, bits);
        if (arithmetic_immediate(table.base)) {
            head.push_back(make(Opcode::SubImmediate, dispatch,
                                {machine::RegisterOperand{selector}, immediate(table.base)},
                                {selector}, index));
        } else if (arithmetic_immediate(negated)) {
            head.push_back(make(Opcode::AddImmediate, dispatch,
                                {machine::RegisterOperand{selector}, immediate(negated)},
                                {selector}, index));
        } else {
            const auto base = new_register(function, bits);
            head.push_back(make(Opcode::MovImmediate, dispatch, {immediate(table.base)}, {}, base));
            head.push_back(make(Opcode::Sub, dispatch,
                                {machine::RegisterOperand{selector}, machine::RegisterOperand{base}},
                                {selector, base}, index));
        }
    }
    std::vector<machine::BlockId> destinations;
    for (const auto entry : table.entries) {
        if (std::find(destinations.begin(), destinations.end(), entry) == destinations.end()) {
            destinations.push_back(entry);
        }
    }
    auto dispatch_index = block_index;
    if (table.bounded) {
        const auto limit = static_cast<std::uint64_t>(table.entries.size() - 1U);
        if (arithmetic_immediate(limit)) {
            auto compare = make(Opcode::CmpImmediate, dispatch,
                                {machine::RegisterOperand{index}, immediate(limit)}, {index},
                                flags_register());
            head.push_back(std::move(compare));
        } else {
            const auto bound = new_register(function, bits);
            head.push_back(make(Opcode::MovImmediate, dispatch, {immediate(limit)}, {}, bound));
            head.push_back(make(Opcode::Cmp, dispatch,
                                {machine::RegisterOperand{index}, machine::RegisterOperand{bound}},
                                {index, bound}, flags_register()));
        }
        const machine::BlockId dispatch_id{static_cast<std::uint32_t>(function.blocks.size())};
        machine::Instruction check;
        check.kind = machine::InstructionKind::ConditionalBranch;
        check.location = dispatch.location;
        check.inline_site = dispatch.inline_site;
        check.operands = {immediate(static_cast<std::uint64_t>(Condition::Hi)),
                          machine::BlockOperand{table.fallback}, machine::BlockOperand{dispatch_id}};
        check.uses = {flags_register()};
        head.push_back(std::move(check));
        machine::Block block;
        block.id = dispatch_id;
        block.location = function.blocks[block_index].location;
        block.label = "jump.dispatch." + std::to_string(dispatch_id.value);
        block.reachable = true;
        block.predecessors = {root};
        block.successors = destinations;
        for (const auto destination : destinations) {
            auto& predecessors = function.blocks[destination.value].predecessors;
            if (destination == table.fallback) {
                predecessors.push_back(dispatch_id);
            } else {
                std::replace(predecessors.begin(), predecessors.end(), root, dispatch_id);
            }
        }
        function.blocks[block_index].successors = {table.fallback, dispatch_id};
        function.blocks.push_back(std::move(block));
        const auto at = std::find(function.layout.begin(), function.layout.end(), root);
        if (at != function.layout.end()) function.layout.insert(at + 1, dispatch_id);
        dispatch_index = function.blocks.size() - 1;
    }
    auto& root_block = function.blocks[block_index];
    for (auto& instruction : head) root_block.instructions.push_back(std::move(instruction));

    std::vector<machine::Instruction> body;
    machine::SymbolOperand symbol;
    symbol.name = jump_table_label(module, function, table_index);
    symbol.jump_table = static_cast<std::uint32_t>(table_index);
    const auto address = new_register(function, 64);
    const bool absolute = model == CodeModel::Large;
    const auto materialize = absolute ? Opcode::AbsoluteAddress :
        model == CodeModel::Tiny ? Opcode::Adr : Opcode::PageAddress;
    body.push_back(make(materialize, dispatch, {symbol}, {}, address));
    const auto entry = new_register(function, 64);
    auto load = make(absolute ? Opcode::Load64 : compact ? Opcode::JumpTableLoad : Opcode::LoadS32,
                     dispatch, {machine::RegisterOperand{address}, machine::RegisterOperand{index},
                                immediate(absolute ? 3 : 2)}, {address, index}, entry);
    if (compact) load.operands.push_back(symbol);
    else if (bits == 32) load.operands.push_back(immediate(1)); // UXTW
    load.may_load = true;
    body.push_back(std::move(load));
    auto target = entry;
    if (!absolute) {
        target = new_register(function, 64);
        auto anchor = address;
        std::vector<machine::Operand> operands;
        if (compact) {
            anchor = new_register(function, 64);
            body.push_back(make(Opcode::JumpTableAnchor, dispatch, {symbol}, {}, anchor));
        }
        operands = {machine::RegisterOperand{anchor}, machine::RegisterOperand{entry}};
        if (compact) operands.push_back(immediate(displacement_shift));
        body.push_back(make(compact ? Opcode::AddShifted : Opcode::Add, dispatch,
                            std::move(operands), {anchor, entry}, target));
    }
    machine::Instruction jump;
    jump.kind = machine::InstructionKind::IndirectBranch;
    jump.exhaustive_targets = dispatch.exhaustive_targets;
    jump.location = dispatch.location;
    jump.inline_site = dispatch.inline_site;
    jump.operands.push_back(machine::RegisterOperand{target});
    jump.uses = {target};
    for (const auto destination : destinations) {
        jump.operands.push_back(machine::BlockOperand{destination});
    }
    body.push_back(std::move(jump));
    auto& dispatch_block = function.blocks[dispatch_index];
    for (auto& instruction : body) dispatch_block.instructions.push_back(std::move(instruction));
}

} // namespace

std::vector<CompactJumpTable> compact_jump_table_layout(
    const machine::Function& function, const Subtarget& subtarget, const CompilerOptions& options) {
    if (function.jump_tables.empty()) return {};
    if (!use_compact_tables(subtarget, options)) return std::vector<CompactJumpTable>(function.jump_tables.size());
    std::vector<const machine::Block*> blocks(function.blocks.size());
    for (const auto& block : function.blocks) blocks[block.id.value] = &block;
    std::vector<std::uint64_t> offsets(blocks.size());
    std::vector<std::optional<std::uint64_t>> dispatches(function.jump_tables.size());
    // The common prologue precedes every offset, so it cancels out.
    std::uint64_t offset = 0;
    for (const auto id : function.layout) {
        offsets[id.value] = offset;
        for (const auto& instruction : blocks[id.value]->instructions) {
            if (instruction.opcode == Opcode::JumpTableAnchor) {
                const auto& symbol = std::get<machine::SymbolOperand>(instruction.operands.front());
                dispatches[*symbol.jump_table] = offset;
            }
            if (emits_word(instruction)) offset += 1U << displacement_shift;
        }
    }
    std::vector<CompactJumpTable> result(dispatches.size());
    for (std::size_t index = 0; index < dispatches.size(); ++index) {
        if (!dispatches[index]) continue;
        result[index].bytes = 4;
        const auto& entries = function.jump_tables[index].entries;
        const auto [first, last] = std::ranges::minmax_element(
            entries, {}, [&](machine::BlockId block) { return offsets[block.value]; });
        const auto anchor = offsets[first->value];
        const auto dispatch = *dispatches[index];
        constexpr auto adr_reach = std::uint64_t{1} << 20;
        if (anchor >= dispatch ? anchor - dispatch >= adr_reach : dispatch - anchor > adr_reach)
            continue;
        const auto span = offsets[last->value] - anchor;
        for (const auto& form : compact_forms) {
            if (span > form.reach) continue;
            result[index] = {*first, form.load, form.bytes};
            break;
        }
    }
    return result;
}

std::string jump_table_label(const hir::Module& module, const machine::Function& function,
                             std::size_t index) {
    return ".Lcross.a64." + hir::label_stem(module.function(function.source)) + ".jump.table." +
           std::to_string(index);
}

bool form_jump_tables(machine::Function& function, const hir::Module& module,
                      const Subtarget& subtarget, const CompilerOptions& options) {
    if (!options.jump_tables || module.function(function.source).naked) return false;
    const auto compact = use_compact_tables(subtarget, options);
    std::unordered_map<std::uint32_t, Definition> definitions;
    for (const auto& block : function.blocks) {
        for (const auto& value : block.instructions) {
            if (value.kind != machine::InstructionKind::Target || value.defs.size() != 1 ||
                value.defs.front().kind != machine::RegisterKind::Virtual) {
                continue;
            }
            Definition definition{decode_opcode(value.opcode), {}, 0};
            for (const auto& operand : value.operands) {
                if (const auto* constant = std::get_if<machine::ImmediateOperand>(&operand)) {
                    definition.immediates.push_back(constant->value);
                } else if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand);
                           reg && definition.operand_bits == 0) {
                    definition.operand_bits = reg->value.mode.bits;
                }
            }
            definitions.emplace(value.defs.front().id, std::move(definition));
        }
    }
    const auto constant = [&](Register value) -> std::optional<std::uint64_t> {
        const auto found = value.kind == machine::RegisterKind::Virtual
                               ? definitions.find(value.id) : definitions.end();
        if (found == definitions.end() || found->second.opcode != Opcode::MovImmediate ||
            found->second.immediates.size() != 1) {
            return std::nullopt;
        }
        return found->second.immediates.front();
    };
    native::JumpTablePolicy policy;
    const auto comparison_bits = [&](Register selector) {
        if (selector.mode.bits == 32 || selector.mode.bits == 64)
            return static_cast<unsigned>(selector.mode.bits);
        // CBZ and CMP use the W view for a narrower virtual register.
        // Preserve that view for both the subtraction and the table range.
        return compact && selector.mode.bits != 0 && selector.mode.bits < 32 ? 32U : 0U;
    };
    // The flags of a comparison with a constant, cmp, cmn, or cmp of a mov,
    // decide a b.eq or b.ne.
    policy.equality_branch = [&](const machine::Block& block)
        -> std::optional<native::EqualityBranch> {
        const auto& branch = block.instructions.back();
        // cbz and cbnz test their register against zero by themselves.
        if (branch.kind == machine::InstructionKind::ConditionalBranch &&
            branch.condition_predicate == machine_opcode(Opcode::BranchZero) &&
            branch.operands.size() == 4) {
            const auto* tested = std::get_if<machine::RegisterOperand>(&branch.operands[0]);
            const auto* nonzero = std::get_if<machine::ImmediateOperand>(&branch.operands[1]);
            const auto* truth = std::get_if<machine::BlockOperand>(&branch.operands[2]);
            const auto* falsity = std::get_if<machine::BlockOperand>(&branch.operands[3]);
            if (!tested || !nonzero || !truth || !falsity ||
                tested->value.kind != machine::RegisterKind::Virtual ||
                !comparison_bits(tested->value)) {
                return std::nullopt;
            }
            native::EqualityBranch result;
            result.selector = tested->value;
            result.comparison_bits = comparison_bits(tested->value);
            result.truth = nonzero->value != 0 ? falsity->target : truth->target;
            result.falsity = nonzero->value != 0 ? truth->target : falsity->target;
            return result;
        }
        if (branch.kind != machine::InstructionKind::ConditionalBranch ||
            !branch.condition_predicate.empty() || branch.operands.size() != 3 ||
            block.instructions.size() < 2) {
            return std::nullopt;
        }
        const auto* condition = std::get_if<machine::ImmediateOperand>(&branch.operands[0]);
        const auto* truth = std::get_if<machine::BlockOperand>(&branch.operands[1]);
        const auto* falsity = std::get_if<machine::BlockOperand>(&branch.operands[2]);
        if (!condition || !truth || !falsity ||
            (condition->value != static_cast<std::uint64_t>(Condition::Eq) &&
             condition->value != static_cast<std::uint64_t>(Condition::Ne))) {
            return std::nullopt;
        }
        const auto at = block.instructions.size() - 2;
        const auto& compare = block.instructions[at];
        if (compare.defs.size() != 1 || compare.defs.front() != flags_register() ||
            compare.operands.size() != 2) {
            return std::nullopt;
        }
        const auto* left = std::get_if<machine::RegisterOperand>(&compare.operands[0]);
        if (!left) return std::nullopt;
        native::EqualityBranch result;
        result.selector = left->value;
        result.test = {at};
        const auto bits = comparison_bits(result.selector);
        if (result.selector.kind != machine::RegisterKind::Virtual || !bits) {
            return std::nullopt;
        }
        result.comparison_bits = bits;
        std::uint64_t value{};
        switch (decode_opcode(compare.opcode)) {
        case Opcode::CmpImmediate:
        case Opcode::CmnImmediate: {
            const auto* right = std::get_if<machine::ImmediateOperand>(&compare.operands[1]);
            if (!right) return std::nullopt;
            value = decode_opcode(compare.opcode) == Opcode::CmpImmediate
                        ? right->value : std::uint64_t{0} - right->value;
            break;
        }
        case Opcode::Cmp: {
            const auto* right = std::get_if<machine::RegisterOperand>(&compare.operands[1]);
            const auto known = right ? constant(right->value) : std::nullopt;
            if (!known) return std::nullopt;
            value = *known;
            // Its mov in this block goes with the test.
            for (std::size_t index = 0; index < at; ++index) {
                const auto& definition = block.instructions[index];
                if (definition.defs.size() == 1 && definition.defs.front() == right->value) {
                    result.test.push_back(index);
                }
            }
            break;
        }
        default: return std::nullopt;
        }
        result.value = value & low_mask(bits);
        const bool equal = condition->value == static_cast<std::uint64_t>(Condition::Eq);
        result.truth = equal ? truth->target : falsity->target;
        result.falsity = equal ? falsity->target : truth->target;
        return result;
    };
    policy.is_phi = [](const machine::Instruction& instruction) {
        return instruction.opcode == Opcode::Phi;
    };
    policy.is_addressable = [&](machine::BlockId block) {
        return std::any_of(function.labels.begin(), function.labels.end(),
                           [&](const machine::Function::LocalLabel& label) {
                               return label.block == block;
                           });
    };
    // A mask, a zero extension, or a right shift bounds a selector.
    policy.selector_maximum = [&](const machine::Block&, Register selector)
        -> std::optional<std::uint64_t> {
        const auto found = selector.kind == machine::RegisterKind::Virtual
                               ? definitions.find(selector.id) : definitions.end();
        if (found == definitions.end()) return std::nullopt;
        const auto& definition = found->second;
        // A narrow register can have upper bits in its compared W view.
        // For those registers only use bounds proved by a full W write.
        if (selector.mode.bits < 32 && definition.opcode != Opcode::Uxtb &&
            definition.opcode != Opcode::Uxth) return std::nullopt;
        switch (definition.opcode) {
        case Opcode::AndImmediate:
            if (definition.immediates.size() != 1) return std::nullopt;
            return definition.immediates.front();
        case Opcode::Uxtb: return 0xffU;
        case Opcode::Uxth: return 0xffffU;
        case Opcode::Ubfx:
            if (definition.immediates.size() != 2 || definition.immediates[1] >= 64) {
                return std::nullopt;
            }
            return low_mask(static_cast<unsigned>(definition.immediates[1]));
        case Opcode::LsrImmediate:
            if (definition.immediates.size() != 1 || definition.immediates.front() == 0 ||
                definition.immediates.front() >= definition.operand_bits) {
                return std::nullopt;
            }
            return low_mask(definition.operand_bits -
                            static_cast<unsigned>(definition.immediates.front()));
        default: return std::nullopt;
        }
    };
    policy.goal = options.optimize_for;
    policy.break_speed_ties_by_size = true;
    policy.costs = jump_table_costs(subtarget, options);
    const auto forwarding = compact && options.optimize_for == OptimizationGoal::MinimumSize
        ? repeated_phi_inputs(function) : std::unordered_map<std::uint32_t, unsigned>{};
    if (!forwarding.empty()) {
        policy.selector_copy_bytes = [&](Register selector) {
            const auto found = forwarding.find(selector.id);
            return found == forwarding.end() ? 0U :
                found->second * (policy.costs.duplicated_copy_bytes + policy.costs.landing.bytes);
        };
    }
    if (!native::form_jump_tables(function, policy)) return false;
    for (std::size_t index = 0; index < function.blocks.size(); ++index) {
        if (function.blocks[index].instructions.empty()) continue;
        if (const auto table = native::jump_table_index(function.blocks[index].instructions.back())) {
            expand(function, module, index, *table, options.code_model, compact);
        }
    }
    return true;
}

} // namespace cross::aarch64
