// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/machine_transform.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/bit_operations.hpp"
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
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

namespace {

// Whether a registry form reads or writes HI or LO, which compiled
// multiplies and divides use too.
bool form_uses_hilo(const InstructionEntry& form) {
    const auto names = [](const std::vector<std::string_view>& resources) {
        return std::any_of(resources.begin(), resources.end(),
                           [](std::string_view name) {
                               return name == "hi" || name == "lo";
                           });
    };
    return names(form.implicit_reads) || names(form.implicit_writes);
}

} // namespace

// Whether the -mtune CPU's unit for an instruction runs beside the
// pipeline: its latency exceeds the issue cycles for which it holds it.
bool MachineLowerer::unit_overlaps(Instruction item) const {
    return subtarget_.latency(item) >
        std::max(1U, subtarget_.instruction_cost(item).issue);
}

machine::Register MachineLowerer::create_hilo_dependency(machine::Function& function) {
    const machine::VirtualRegisterId id{
        static_cast<std::uint32_t>(function.virtual_registers.size())};
    function.virtual_registers.push_back(machine::i1);
    function.virtual_register_classes.push_back(
        machine::VirtualRegisterClass::Memory);
    function.virtual_register_assignments.push_back(std::nullopt);
    function.rematerialized_immediates.push_back(std::nullopt);
    return machine::Register::virtual_register(id, machine::i1);
}

bool MachineLowerer::indexed_operation_writes_hilo(
    const machine::Instruction& instruction) const {
    const auto opcode = decode_opcode(instruction.opcode);
    if (opcode != Opcode::IndexedAddress &&
        opcode != Opcode::AggregateIndexedLoad &&
        opcode != Opcode::IndexedLoadSigned &&
        opcode != Opcode::IndexedLoadUnsigned &&
        opcode != Opcode::FindexedLoad) {
        return false;
    }
    if (instruction.operands.empty()) return false;
    const auto* scale = std::get_if<machine::ImmediateOperand>(
        &instruction.operands.back());
    return scale && scale->value > 1 &&
        !std::has_single_bit(scale->value);
}

bool MachineLowerer::atomic_hilo_operation(const machine::Instruction& instruction) const {
    const auto opcode = decode_opcode(instruction.opcode);
    if (opcode == Opcode::Machine) {
        return form_uses_hilo(subtarget_.target().instructions.at(
            std::get<machine::ImmediateOperand>(instruction.operands.front())
                .value));
    }
    return opcode == Opcode::Mul || opcode == Opcode::MulAcc ||
        opcode == Opcode::Sdiv ||
        opcode == Opcode::Udiv || opcode == Opcode::Srem ||
        opcode == Opcode::Urem || opcode == Opcode::Sdivrem ||
        opcode == Opcode::Udivrem || opcode == Opcode::Mulhs ||
        opcode == Opcode::Mulhu ||
        indexed_operation_writes_hilo(instruction);
}

// A built-in observes the most recent source write along its CFG
// path. Compiler-selected clobbers do not kill that logical value. A
// return observes what the caller left, unless the ABI lists HI and LO
// among its clobbers.
void MachineLowerer::preserve_hilo(machine::Function& function, std::size_t entry_copies) {
    if (release6(subtarget_)) return;
    if (subtarget_.has_feature(Feature::Rsp)) {
        fold_pointer_offsets(function);
        machine::for_each_instruction(function, [&](const machine::Instruction& op) {
            if (atomic_hilo_operation(op))
                diagnostics_.error(op.location, op.opcode == Opcode::Mul
                    ? "RSP scalar multiply needs a free vector accumulator"
                    : "the RSP has no scalar instruction for this product, division or remainder");
        });
        return;
    }
    static constexpr std::array<std::string_view, 5> resources{"hi", "lo", "hi1", "lo1", "sa"};
    const auto count = subtarget_.has_feature(Feature::Mmi) ? resources.size() : 2U;
    const auto mask = [&](auto test) {
        unsigned result = 0;
        for (unsigned i = 0; i < count; ++i)
            if (test(resources[i])) result |= 1U << i;
        return result;
    };
    const auto resource_mask = [&](const auto& names) {
        return mask([&](auto name) { return std::ranges::find(names, name) != names.end(); });
    };
    const auto form = [&](const machine::Instruction& op) -> const InstructionEntry* {
        if (op.opcode != Opcode::Machine) return nullptr;
        return &subtarget_.target().instructions.at(
            std::get<machine::ImmediateOperand>(op.operands.front()).value);
    };
    const auto compiler_clobber = [&](const machine::Instruction& op) -> unsigned {
        if (op.kind == machine::InstructionKind::Call)
            return mask([&](auto name) { return call_changes(hir_, op, name); });
        return op.opcode != Opcode::Machine && atomic_hilo_operation(op) ? 3U : 0U;
    };
    const auto& entity = hir_.function(function.source);
    unsigned kept = 0;
    if (!naked_ && !entity.dynamic_registers && !managed_fully_custom(hir_, entity)) {
        const auto& abi = *abi_model(function.abi);
        kept = mask([&](auto name) { return !abi_clobbers(abi, name, false); });
    }
    bool reads = false, writes = false, clobbers = false;
    machine::for_each_instruction(function, [&](const machine::Instruction& op) {
        const auto* entry = form(op);
        if (!entry) return;
        reads |= resource_mask(entry->implicit_reads) != 0;
        writes |= (resource_mask(entry->implicit_writes) & kept) != 0;
    });
    if (!reads && !kept) return;
    // A constant index is an offset, not a multiplication.
    fold_pointer_offsets(function);
    machine::for_each_instruction(function, [&](const machine::Instruction& op) {
        clobbers |= compiler_clobber(op) != 0;
    });
    const auto repeated = [&] {
        const auto runs = native::estimated_block_frequencies(function, 64);
        std::uint64_t changes = 0;
        for (const auto& block : function.blocks)
            for (const auto& op : block.instructions)
                if (compiler_clobber(op) & kept) changes += runs[block.id.value];
        return changes > runs[function.entry.value];
    };
    const auto mode = subtarget_.has_feature(Feature::Mips3) ? machine::i64 : machine::i32;
    const auto transfer = [&](std::string_view name, machine::Register reg, bool save,
                              const machine::Instruction& around) {
        const auto& target = subtarget_.target();
        const auto forms = find_instruction_forms(target, name);
        const auto selected = std::ranges::find_if(forms, [&](const InstructionEntry* candidate) {
            return candidate->operands.front().value_bits == mode.bits &&
                !subtarget_.form_conflict(*candidate);
        });
        auto op = target_instruction(Opcode::Machine, around.location);
        op.inline_site = around.inline_site;
        op.take_debug_place(around);
        op.has_side_effects = true;
        op.operands.push_back(immediate_operand(
            instruction_form_id(target, **selected).value, 0, machine::i32));
        op.operands.push_back(register_operand(reg));
        (save ? op.defs : op.uses).push_back(reg);
        return op;
    };
    static constexpr std::array<std::string_view, resources.size()> loads{
        "$::_mfhi", "$::_mflo", "$::_mfhi1", "$::_mflo1", "$::_mfsa"};
    static constexpr std::array<std::string_view, resources.size()> stores{
        "$::_mthi", "$::_mtlo", "$::_mthi1", "$::_mtlo1", "$::_mtsa"};
    // Where the source writes them itself, or compiled code changes them
    // more often than the function runs, the caller's values wait in
    // registers from the entry to each return.
    if (writes || (kept && clobbers && repeated())) {
        auto& code = function.blocks[function.entry.value].instructions;
        const auto first = code[entry_copies];
        std::array<std::optional<machine::Register>, resources.size()> incoming;
        auto at = static_cast<std::ptrdiff_t>(entry_copies);
        for (unsigned index = 0; index < incoming.size(); ++index) {
            if ((kept & (1U << index)) == 0) continue;
            incoming[index] = create_integer_temporary(function, mode, first.location, "hilo.save");
            code.insert(code.begin() + at++, transfer(loads[index], *incoming[index], true, first));
        }
        for (auto& block : function.blocks) {
            if (block.instructions.empty() ||
                block.instructions.back().kind != machine::InstructionKind::Return) continue;
            for (unsigned index = 0; index < incoming.size(); ++index) {
                if (!incoming[index]) continue;
                auto store = transfer(stores[index], *incoming[index], false, block.instructions.back());
                block.instructions.insert(block.instructions.end() - 1, std::move(store));
            }
        }
        kept = 0;
    }
    if (!clobbers || (!reads && !kept)) return;
    const auto before = [&](const machine::Instruction& op, unsigned live) {
        if (op.kind == machine::InstructionKind::Return) return live | kept;
        const auto* entry = form(op);
        if (!entry) return live;
        return (live & ~resource_mask(entry->implicit_writes)) |
            resource_mask(entry->implicit_reads);
    };
    std::vector<unsigned> live_in(function.blocks.size());
    std::vector<unsigned> live_out(function.blocks.size());
    bool changed;
    do {
        changed = false;
        for (auto& block : std::views::reverse(function.blocks)) {
            unsigned live = 0;
            for (const auto successor : block.successors)
                live |= live_in[successor.value];
            live_out[block.id.value] = live;
            for (const auto& op : std::views::reverse(block.instructions))
                live = before(op, live);
            changed |= live != std::exchange(live_in[block.id.value], live);
        }
    } while (changed);

    for (auto& block : function.blocks) {
        auto live = live_out[block.id.value];
        std::vector<unsigned> needs(block.instructions.size());
        for (auto i = block.instructions.size(); i-- != 0;) {
            needs[i] = live & compiler_clobber(block.instructions[i]);
            live = before(block.instructions[i], live);
        }
        if (std::ranges::none_of(needs, [](unsigned needed) { return needed != 0; }))
            continue;
        std::vector<machine::Instruction> code;
        for (std::size_t i = 0; i < block.instructions.size(); ++i) {
            auto& op = block.instructions[i];
            std::array<std::optional<machine::Instruction>, resources.size()> restores;
            for (unsigned index = 0; index < restores.size(); ++index) {
                if ((needs[i] & (1U << index)) == 0) continue;
                const auto reg = create_integer_temporary(function, mode, op.location, "hilo.save");
                code.push_back(transfer(loads[index], reg, true, op));
                restores[index] = transfer(stores[index], reg, false, op);
            }
            code.push_back(std::move(op));
            for (auto& restore : restores)
                if (restore) code.push_back(std::move(*restore));
        }
        block.instructions = std::move(code);
    }
}

std::optional<MachineLowerer::HiloSplit> MachineLowerer::hilo_split(
    const machine::Instruction& instruction) const {
    if (instruction.kind != machine::InstructionKind::Target ||
        instruction.uses.size() < 2 || instruction.defs.empty() ||
        subtarget_.has_feature(Feature::FixR4000)) {
        return std::nullopt;
    }
    const auto opcode = decode_opcode(instruction.opcode);
    const auto bits = instruction.defs.front().mode.bits;
    if (opcode == Opcode::Mul) {
        if (instruction.defs.size() != 1 ||
            (bits <= 32 ? selects_three_operand_multiply(subtarget_) ||
                              selects_gpr_mult(subtarget_)
                        : !subtarget_.has_feature(Feature::Mips3) ||
                              selects_octeon_dmul(subtarget_))) {
            return std::nullopt;
        }
        return HiloSplit{Opcode::MulStart, true, false};
    }
    const bool divide = opcode == Opcode::Sdiv || opcode == Opcode::Udiv ||
        opcode == Opcode::Srem || opcode == Opcode::Urem ||
        opcode == Opcode::Sdivrem || opcode == Opcode::Udivrem;
    if (instruction.uses.size() != 2 ||
        instruction.defs.size() !=
            (opcode == Opcode::Sdivrem || opcode == Opcode::Udivrem ? 2U : 1U) ||
        (bits > 32 && !subtarget_.has_feature(Feature::Mips3)) ||
        (divide && subtarget_.has_feature(Feature::FixR4400))) {
        return std::nullopt;
    }
    using I = Instruction;
    const bool wide = bits > 32;
    std::optional<HiloSplit> split;
    I item{};
    switch (opcode) {
    case Opcode::Mulhs:
        split = HiloSplit{Opcode::MulStart, false, true};
        item = wide ? I::Dmult : I::Mult;
        break;
    case Opcode::Mulhu:
        split = HiloSplit{Opcode::MultuStart, false, true};
        item = wide ? I::Dmultu : I::Multu;
        break;
    case Opcode::Sdiv:
    case Opcode::Srem:
    case Opcode::Sdivrem:
        split = HiloSplit{Opcode::DivStart, opcode != Opcode::Srem,
                          opcode != Opcode::Sdiv};
        item = wide ? I::Ddiv : I::Div;
        break;
    case Opcode::Udiv:
    case Opcode::Urem:
    case Opcode::Udivrem:
        split = HiloSplit{Opcode::DivuStart, opcode != Opcode::Urem,
                          opcode != Opcode::Udiv};
        item = wide ? I::Ddivu : I::Divu;
        break;
    default: return std::nullopt;
    }
    if (!unit_overlaps(item)) return std::nullopt;
    return split;
}

// A full product is selected as two word operations. Recognize a
// straight-line chain of these pairs and their unsigned carries before
// scheduling splits them apart. No intervening operation can touch HI/LO.
std::size_t MachineLowerer::product_sum(std::span<const machine::Instruction> code,
                               const std::vector<unsigned>& uses) {
    using R = machine::Register;
    const auto word = [&](std::size_t i, Opcode op) {
        const auto& v = code[i];
        return v.opcode == op && v.defs.size() == 1 && v.uses.size() == 2 &&
               v.defs[0].kind == machine::RegisterKind::Virtual && v.defs[0].mode.bits <= 32;
    };
    const auto product = [&](std::size_t i) {
        return word(i, Opcode::Mul) && code[i].defs[0].mode.bits == 32 &&
               (word(i + 1, Opcode::Mulhs) || word(i + 1, Opcode::Mulhu)) &&
               code[i].uses == code[i + 1].uses;
    };
    if (code.size() < 8 || !product(0)) return 0;
    const auto add = [&](std::size_t i, R a, R b) {
        const auto& inputs = code[i].uses;
        return word(i, Opcode::Add) && ((inputs[0] == a && inputs[1] == b) ||
                                       (inputs[0] == b && inputs[1] == a));
    };
    std::size_t end = 2;
    auto low = code[0].defs[0], high = code[1].defs[0];
    while (end + 6 <= code.size() && product(end)) {
        const auto x = code[end].defs[0], y = code[end + 1].defs[0];
        if (!add(end + 2, low, x) || !word(end + 3, Opcode::CmpUlt) ||
            !add(end + 4, high, y)) break;
        const auto sum = code[end + 2].defs[0];
        const auto& test = code[end + 3];
        const auto upper = code[end + 4].defs[0];
        if (test.uses[0] != sum || (test.uses[1] != low && test.uses[1] != x) ||
            !add(end + 5, upper, test.defs[0])) break;
        // The old low word also feeds the preceding carry from the
        // second addition onwards. Neither half may escape the chain.
        if (uses[low.id] != 1U + (end != 2) + (test.uses[1] == low) ||
            uses[x.id] != 1U + (test.uses[1] == x) || uses[y.id] != 1 ||
            uses[high.id] != 1 || uses[test.defs[0].id] != 1 || uses[upper.id] != 1) break;
        low = sum;
        high = code[end + 5].defs[0];
        end += 6;
    }
    return end > 2 ? end : 0;
}

bool MachineLowerer::split_hilo_operations(machine::Function& function) {
    // Release 6 has no HI and LO.
    if (release6(subtarget_)) return false;
    std::vector<unsigned> uses;
    if (!naked_ && options_.machine_combine && options_.register_allocation &&
        subtarget_.has_feature(Feature::Mips32) && !subtarget_.has_feature(Feature::Mips3) &&
        subtarget_.has_feature(Feature::HiloInterlocks) && !subtarget_.has_feature(Feature::FixR4000)) {
        const auto available = [&](const char* name) {
            const auto cost = find_instruction_cost(subtarget_.target(), name);
            return cost && subtarget_.has_instruction(*cost);
        };
        if (available("madd") && available("maddu")) {
            uses.resize(function.virtual_registers.size());
            for (const auto& block : function.blocks) for (const auto& i : block.instructions)
                for (auto r : i.uses)
                    if (r.kind == machine::RegisterKind::Virtual) ++uses[r.id];
        }
    }
    bool changed = false;
    for (auto& block : function.blocks) {
        std::optional<machine::Register> completed_hilo;
        std::vector<machine::Instruction> expanded;
        expanded.reserve(block.instructions.size());
        auto& code = block.instructions;
        for (std::size_t n = 0; n < code.size(); ++n) {
            auto& instruction = code[n];
            const auto count = !uses.empty() && instruction.opcode == Opcode::Mul
                ? product_sum(std::span(code).subspan(n), uses) : 0;
            if (count) {
                const auto end = n + count;
                const auto emit = [&](machine::Instruction op) {
                    if (completed_hilo) op.uses.push_back(*completed_hilo);
                    completed_hilo = create_hilo_dependency(function);
                    op.defs.push_back(*completed_hilo);
                    expanded.push_back(std::move(op));
                };
                for (auto j = n; j < end; j += j == n ? 2 : 6) {
                    const bool sign = code[j + 1].opcode == Opcode::Mulhs;
                    auto& mul = code[j];
                    mul.opcode = j == n ? (sign ? Opcode::MulStart : Opcode::MultuStart)
                        : (sign ? Opcode::WordProductAccumulate : Opcode::UnsignedProductAccumulate);
                    mul.defs.clear();
                    emit(std::move(mul));
                }
                for (bool high : {false, true}) {
                    const auto& add = code[end - (high ? 1 : 4)];
                    auto read = target_instruction(high ? Opcode::MoveFromHi : Opcode::MoveFromLo, add.location);
                    read.inline_site = add.inline_site;
                    read.take_debug_place(add);
                    read.defs = add.defs;
                    emit(std::move(read));
                }
                n = end - 1;
                changed = true;
                continue;
            }
            auto split = hilo_split(instruction);
            // A word product and its high half share both operands.
            // Signedness only affects HI. Keep the two reads on the
            // same dependency chain as a quotient and remainder.
            if (options_.machine_combine && !naked_ && !subtarget_.has_feature(Feature::FixR4000) &&
                instruction.opcode == Opcode::Mul && instruction.defs.size() == 1 && n + 1 < code.size()) {
                const auto& upper = code[n + 1];
                const auto bits = instruction.defs.front().mode.bits;
                if ((upper.opcode == Opcode::Mulhu || upper.opcode == Opcode::Mulhs) &&
                    upper.defs.size() == 1 &&
                    (bits == 32 || (bits == 64 && subtarget_.has_feature(Feature::Mips3))) &&
                    upper.defs.front().mode.bits == bits && instruction.uses.size() == 2 &&
                    instruction.uses == upper.uses && !instruction.patch && !upper.patch) {
                    split = HiloSplit{upper.opcode == Opcode::Mulhu ? Opcode::MultuStart
                                                                  : Opcode::MulStart, true, true};
                    instruction.defs.push_back(upper.defs.front());
                    ++n;
                }
            }
            if (split) {
                const auto results = instruction.defs;
                const auto location = instruction.location;
                const auto inline_site = instruction.inline_site;
                const auto state = instruction.debug_state, order = instruction.debug_order;
                auto token = create_hilo_dependency(function);
                instruction.opcode = split->start;
                instruction.defs = {token};
                if (completed_hilo) {
                    instruction.uses.push_back(*completed_hilo);
                }
                expanded.push_back(std::move(instruction));
                // Each read passes the token on, so the next writer
                // follows both of a division's reads.
                std::size_t result = 0;
                for (const bool high : {false, true}) {
                    if (!(high ? split->high : split->low)) continue;
                    auto read = target_instruction(
                        high ? Opcode::MoveFromHi : Opcode::MoveFromLo,
                        location);
                    read.inline_site = inline_site;
                    read.debug_state = state;
                    read.debug_order = order;
                    read.uses.push_back(token);
                    token = create_hilo_dependency(function);
                    read.defs = {results[result++], token};
                    expanded.push_back(std::move(read));
                }
                completed_hilo = token;
                changed = true;
                continue;
            }
            if (atomic_hilo_operation(instruction)) {
                if (completed_hilo) {
                    instruction.uses.push_back(*completed_hilo);
                }
                const auto completed = create_hilo_dependency(function);
                instruction.defs.push_back(completed);
                completed_hilo = completed;
                changed = true;
            }
            expanded.push_back(std::move(instruction));
        }
        block.instructions = std::move(expanded);
    }
    return changed;
}

// Keep a modular word reduction in HI/LO along a straight-line loop.
// The entry and exit also cover a zero-trip path that forwards the
// accumulator's seed. No instruction in the loop may observe
// the accumulator or occupy HI/LO independently of the reduction.
bool MachineLowerer::form_hilo_reductions(machine::Function& function) const {
    using I = Instruction;
    using K = machine::InstructionKind;
    using R = machine::Register;
    if (naked_ || !options_.machine_combine || !options_.register_allocation ||
        options_.optimize_for != OptimizationGoal::Speed ||
        release6(subtarget_) || !subtarget_.has_feature(Feature::HiloInterlocks) ||
        !(subtarget_.has_feature(Feature::Mips32) || subtarget_.has_feature(Feature::Mips64) ||
          subtarget_.has_feature(Feature::Allegrex)) ||
        subtarget_.has_feature(Feature::FixR4000)) return false;
    const auto madd = find_instruction_cost(subtarget_.target(), "madd");
    const auto msub = find_instruction_cost(subtarget_.target(), "msub");
    const auto mthi = find_instruction_cost(subtarget_.target(), "mthi");
    if (!madd || !msub || !mthi || !subtarget_.has_instruction(*madd)) return false;

    // A function using explicit HI/LO has its own liveness and save rules.
    // Apply this transform only to managed, compiler-owned accumulators.
    for (const auto& block : function.blocks) {
        for (const auto& word : block.instructions) {
            if (decode_opcode(word.opcode) == Opcode::Machine) return false;
        }
    }

    struct Site {
        machine::BlockId block;
        std::size_t index;
        bool operator==(const Site&) const = default;
    };
    const auto& blocks = function.blocks;
    const auto code = [&](machine::BlockId block) -> const auto& {
        return blocks[block.value].instructions;
    };
    const auto at = [&](Site site) -> const auto& {
        return code(site.block)[site.index];
    };
    std::vector<std::optional<Site>> defs(function.virtual_registers.size());
    std::vector<std::vector<Site>> uses(defs.size());
    for (const auto& block : blocks) {
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            const auto& word = block.instructions[index];
            for (auto reg : word.defs)
                if (reg.kind == machine::RegisterKind::Virtual)
                    defs[reg.id] = Site{block.id, index};
            for (auto reg : word.uses)
                if (reg.kind == machine::RegisterKind::Virtual)
                    uses[reg.id].push_back({block.id, index});
        }
    }
    const auto definition = [&](R reg) -> std::optional<Site> {
        if (reg.kind != machine::RegisterKind::Virtual || reg.mode != machine::i32 ||
            function.virtual_register_classes[reg.id] != machine::VirtualRegisterClass::Integer)
            return std::nullopt;
        return defs[reg.id];
    };
    const auto cost = [&](InstructionCostId word) {
        const auto info = subtarget_.instruction_cost(word);
        return std::max(info.issue, info.latency);
    };
    const auto issue = [&](I word) { return subtarget_.instruction_cost(word).issue; };
    const auto ordinary_product = selects_three_operand_multiply(subtarget_)
        ? issue(I::Mul) : issue(I::Mult) + issue(I::Mflo);
    const auto boundary = cost(*mthi) + cost(I::Mtlo) + cost(I::Mflo);
    const auto frequencies = native::estimated_block_frequencies(function, 64);
    struct Reduction {
        Site phi;
        Site product;
        Site update;
        std::optional<Site> exit_phi;
        machine::BlockId entry, exit;
        R seed, result;
        Opcode operation;
    };
    std::vector<Reduction> reductions;
    std::vector<bool> claimed(blocks.size());
    for (const auto& header : blocks) {
        if (!header.reachable || header.predecessors.size() != 2 ||
            code(header.id).empty() || !phi_instruction(code(header.id).front())) continue;

        for (auto latch : header.predecessors) {
            const auto entry = header.predecessors[header.predecessors.front() == latch];
            const auto& incoming = blocks[entry.value];
            if (incoming.instructions.empty()) continue;
            bool guarded = incoming.successors.size() == 2 &&
                incoming.instructions.back().kind == K::ConditionalBranch;
            if (!guarded && (incoming.successors.size() != 1 ||
                incoming.instructions.back().kind != K::Branch)) continue;
            std::vector<machine::BlockId> path;
            auto cursor = latch;
            while (cursor != header.id && cursor != entry) {
                const auto& node = blocks[cursor.value];
                if (node.predecessors.size() != 1) break;
                path.push_back(cursor);
                cursor = node.predecessors.front();
                if (path.size() >= blocks.size()) break;
            }
            if (cursor != header.id) continue;
            path.push_back(header.id);
            std::ranges::reverse(path);
            const auto in_loop = [&](machine::BlockId block) {
                return std::ranges::find(path, block) != path.end();
            };
            std::optional<machine::BlockId> exit;
            machine::BlockId test;
            bool valid = true;
            for (std::size_t i = 0; i < path.size(); ++i) {
                const auto& node = blocks[path[i].value];
                const auto next = path[(i + 1) % path.size()];
                if (claimed[node.id.value] || node.instructions.empty() ||
                    std::ranges::find(node.successors, next) == node.successors.end()) {
                    valid = false;
                    break;
                }
                const auto& transfer = node.instructions.back();
                if (node.successors.size() == 1 && transfer.kind == K::Branch) continue;
                if (exit || node.successors.size() != 2 ||
                    transfer.kind != K::ConditionalBranch) {
                    valid = false;
                    break;
                }
                const auto target = node.successors[node.successors.front() == next];
                if (in_loop(target)) {
                    valid = false;
                    break;
                }
                exit = target;
                test = node.id;
            }
            if (!valid || !exit || (test != header.id && test != latch) ||
                claimed[entry.value] || claimed[exit->value]) continue;
            const auto& outgoing = blocks[exit->value];
            // The enter edge can have a private chain of blocks that
            // form the starting addresses. Seed before its guard only
            // when that whole chain leaves HI/LO alone.
            auto start = entry;
            std::vector<machine::BlockId> setup;
            if (!guarded && outgoing.predecessors.size() == 2) {
                while (!claimed[start.value] && !in_loop(start)) {
                    const auto& node = blocks[start.value];
                    if (node.instructions.empty()) break;
                    if (node.successors.size() == 2) {
                        guarded = node.instructions.back().kind == K::ConditionalBranch;
                        break;
                    }
                    if (node.predecessors.size() != 1 || node.successors.size() != 1 ||
                        node.instructions.back().kind != K::Branch || setup.size() >= blocks.size()) break;
                    setup.push_back(start);
                    start = node.predecessors.front();
                }
            }
            if (guarded) {
                const auto& guard = blocks[start.value];
                if (start == *exit || outgoing.predecessors.size() != 2 ||
                    std::ranges::find(outgoing.predecessors, start) == outgoing.predecessors.end() ||
                    std::ranges::find(guard.successors, *exit) == guard.successors.end()) continue;
            } else if (outgoing.predecessors.size() != 1) {
                continue;
            }

            for (std::size_t i = 0; i < header.instructions.size(); ++i) {
                const auto& phi = header.instructions[i];
                if (!phi_instruction(phi)) break;
                const auto state = phi.defs.front();
                if (!definition(state) || phi.operands.size() != 4) continue;
                const auto edge = [&](std::size_t j) {
                    return std::get<machine::BlockOperand>(phi.operands[j]).target;
                };
                const auto input = [&](std::size_t j) {
                    return std::get<machine::RegisterOperand>(phi.operands[j]).value;
                };
                const bool first_is_entry = edge(0) == entry;
                if (edge(first_is_entry ? 2 : 0) != latch) continue;
                auto seed = input(first_is_entry ? 1 : 3);
                const auto update_reg = input(first_is_entry ? 3 : 1);
                const auto update = definition(update_reg);
                if (!update || !in_loop(update->block)) continue;
                const auto& sum = at(*update);
                const bool subtract = sum.opcode == Opcode::Sub;
                if ((!subtract && sum.opcode != Opcode::Add) || sum.uses.size() != 2 ||
                    sum.patch || sum.has_side_effects) continue;
                const bool first_is_state = sum.uses.front() == state;
                if (!first_is_state && (subtract || sum.uses.back() != state)) continue;
                const auto product_reg = sum.uses[first_is_state ? 1 : 0];
                const auto product = definition(product_reg);
                if (!product || !in_loop(product->block) || uses[product_reg.id].size() != 1 ||
                    uses[product_reg.id].front() != *update) continue;
                const auto& mul = at(*product);
                if (mul.opcode != Opcode::Mul || mul.uses.size() != 2 ||
                    mul.patch || mul.has_side_effects) continue;

                // At a head test the previous iteration's value is
                // still in HI/LO. At a latch test it is the new value.
                const bool exit_before_sum = test == header.id && header.id != latch &&
                    update->block != header.id;
                const auto result = exit_before_sum ? state : update_reg;
                auto final_register = result;
                std::optional<Site> exit_phi;
                if (guarded) {
                    // The zero-trip edge and the backedge's exit read
                    // the same hardware accumulator at their join.
                    for (std::size_t j = 0; j < outgoing.instructions.size(); ++j) {
                        const auto& merge = outgoing.instructions[j];
                        if (!phi_instruction(merge)) break;
                        if (merge.operands.size() != 4) continue;
                        const auto first = std::get<machine::BlockOperand>(merge.operands[0]).target;
                        const auto skipped = std::get<machine::RegisterOperand>(
                            merge.operands[first == start ? 1 : 3]).value;
                        const auto taken = std::get<machine::RegisterOperand>(
                            merge.operands[first == start ? 3 : 1]).value;
                        if (taken != result) continue;
                        if (skipped != seed) {
                            // Rematerialized equal constants have different
                            // names. Only the skipped one must reach start.
                            const auto literal = [&](R reg) -> const machine::ImmediateOperand* {
                                const auto site = definition(reg);
                                if (!site || at(*site).opcode != Opcode::Constant ||
                                    at(*site).operands.size() != 1) return nullptr;
                                return std::get_if<machine::ImmediateOperand>(&at(*site).operands.front());
                            };
                            const auto* a = literal(skipped);
                            const auto* b = literal(seed);
                            if (!a || !b || a->value != b->value) continue;
                            seed = skipped;
                        }
                        final_register = merge.defs.front();
                        exit_phi = Site{*exit, j};
                        break;
                    }
                    if (!exit_phi) continue;
                }
                const auto legal_uses = [&](R reg, Site recurrence_use) {
                    return std::ranges::all_of(uses[reg.id], [&](Site use) {
                        if (in_loop(use.block)) return use == recurrence_use;
                        // A successor PHI consumes its input on the
                        // edge, before the exit's accumulator read.
                        if (reg != result) return false;
                        if (guarded) return exit_phi == use;
                        return use.block != *exit || !phi_instruction(at(use));
                    });
                };
                if (!legal_uses(state, *update) ||
                    !legal_uses(update_reg, {header.id, i})) continue;
                if (uses[result.id].size() < 2) continue;

                // Other multiplies, divides, calls and ABI-visible
                // register effects would interfere with the recurrence.
                const auto conflicts = [&](machine::BlockId block) {
                    const auto& words = code(block);
                    for (std::size_t j = 0; j < words.size(); ++j) {
                        const auto& word = words[j];
                        if (Site{block, j} == *product) continue;
                        if (word.kind == K::Call || word.patch || word.delay_slot ||
                            atomic_hilo_operation(word) ||
                            split_hilo_start(decode_opcode(word.opcode)) ||
                            split_hilo_read(decode_opcode(word.opcode))) return true;
                    }
                    return false;
                };
                if (std::ranges::any_of(path, conflicts) ||
                    std::ranges::any_of(setup, conflicts)) continue;
                const auto word = subtract ? *msub : *madd;
                if (!subtarget_.has_instruction(word)) continue;
                const auto add = subtract ? I::Subu : I::Addu;
                // Independent products can overlap other iterations.
                // Compare their issue floor with the new HI/LO recurrence.
                const auto before = std::max(ordinary_product + issue(add), subtarget_.latency(add));
                const auto after = cost(word);
                if (before <= after) continue;
                const auto visits = std::max<std::uint64_t>(1, frequencies[start.value]);
                const auto iterations = frequencies[update->block.value] / visits;
                if (boundary / (before - after) >= iterations) continue;

                reductions.push_back({{header.id, i}, *product, *update, exit_phi,
                                      start, *exit, seed, final_register,
                                      subtract ? Opcode::WordProductSubtract
                                               : Opcode::WordProductAccumulate});
                claimed[start.value] = claimed[exit->value] = true;
                for (const auto block : setup) claimed[block.value] = true;
                for (const auto block : path) claimed[block.value] = true;
                break;
            }
            if (claimed[header.id.value]) break;
        }
    }

    for (const auto& reduction : reductions) {
        const auto& sum = at(reduction.update);
        const auto& product = at(reduction.product);
        auto accumulate = target_instruction(reduction.operation, sum.location);
        accumulate.inline_site = sum.inline_site;
        accumulate.take_debug_place(sum);
        accumulate.uses = {product.uses[0], product.uses[1]};
        accumulate.operands = {register_operand(product.uses[0]),
                               register_operand(product.uses[1])};
        accumulate.has_side_effects = true;

        auto initialize = target_instruction(Opcode::WordAccumulatorInit, sum.location);
        initialize.inline_site = sum.inline_site;
        initialize.uses = {reduction.seed};
        initialize.operands = {register_operand(reduction.seed)};
        initialize.has_side_effects = true;

        auto finish = target_instruction(Opcode::WordAccumulatorResult, sum.location);
        finish.inline_site = sum.inline_site;
        finish.defs = {reduction.result};
        finish.has_side_effects = true;

        auto& words = function.blocks[reduction.update.block.value].instructions;
        words[reduction.update.index] = std::move(accumulate);
        const auto erase = [&](Site site) {
            auto& instructions = function.blocks[site.block.value].instructions;
            instructions.erase(instructions.begin() + static_cast<std::ptrdiff_t>(site.index));
        };
        erase(reduction.product);
        erase(reduction.phi);
        if (reduction.exit_phi) erase(*reduction.exit_phi);
        auto& entry_words = function.blocks[reduction.entry.value].instructions;
        entry_words.insert(entry_words.end() - 1, std::move(initialize));
        auto& exit_words = function.blocks[reduction.exit.value].instructions;
        exit_words.insert(std::ranges::find_if_not(exit_words, phi_instruction), std::move(finish));
    }
    return !reductions.empty();
}

} // namespace detail

} // namespace cross::mips
