// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/backend.hpp"

#include "backend/native/control_flow.hpp"
#include "backend/native/jump_tables.hpp"
#include "backend/native/known_bits.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/variable_locations.hpp"
#include "backend/native/word_offsets.hpp"
#include "middle/mir_share.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/arm/machine.hpp"

#include <algorithm>
#include <bit>
#include <map>

namespace cross::arm {
namespace {

using machine::InstructionKind;
using native::register_operand;
using native::immediate_operand;

native::JumpTableCosts costs(const Subtarget& cpu, OptimizationGoal goal) {
    // Original Thumb scales the index separately and reads an absolute
    // target. Include the pool word that holds the table address.
    const Encoding state(cpu);
    if (state.t16) return {{2, 4}, {10, 16}, {2, 4}, {1, 2}, {2, 2}, {6, 10}, {3, 6}, 4, 2};
    // T32 dispatch loads its unsigned halfword offset relative to PC.
    // Layout can still shrink that to a byte for near destinations.
    if (state.thumb) return {{2, 4}, {6, 10}, {2, 4}, {1, 4}, {1, 2}, {5, 12}, {2, 8}, 2, 2};
    // A32 can guard the PC load itself. Its PC bias leaves a word
    // for the default branch even when the index needs no check.
    if (goal == OptimizationGoal::Speed)
        return {{2, 8}, {6, 12}, {1, 4}, {1, 4}, {1, 4}, {5, 12}, {2, 8}, 4, 4};
    return {{2, 8}, {9, 24}, {2, 8}, {1, 4}, {1, 4}, {5, 12}, {2, 8}, 4, 4};
}

std::optional<native::EqualityBranch> equality_branch(const machine::Block& block) {
    const auto& code = block.instructions;
    if (code.size() < 2 || code.back().kind != InstructionKind::ConditionalBranch) return {};
    const auto& cmp = code[code.size() - 2];
    if (cmp.opcode != Op::Cmp || cmp.uses.size() != 1 ||
        cmp.uses.front().kind != machine::RegisterKind::Virtual) return {};
    const auto& args = code.back().operands;
    const auto cond = std::get<machine::ImmediateOperand>(args.front()).value;
    if (cond > Ne) return {};
    const auto yes = std::get<machine::BlockOperand>(args[cond == Eq ? 1 : 2]).target;
    const auto no = std::get<machine::BlockOperand>(args[cond == Eq ? 2 : 1]).target;
    const auto key = std::get<machine::ImmediateOperand>(cmp.operands[1]).value;
    return native::EqualityBranch{cmp.uses[0], key, yes, no, {code.size() - 2}, 32};
}

void dispatch(machine::Function& f, const hir::Module& module, machine::Block& head, std::size_t index,
              Encoding encoding, OptimizationGoal goal, bool pic) {
    auto& table = f.jump_tables[index];
    auto jump = std::move(head.instructions.back());
    head.instructions.pop_back();
    auto* block = &head;
    auto key = jump.uses.front();
    const auto temp = [&] { return native::clone_register(f, key); };
    const auto make = [&](Op op, machine::Register to, std::initializer_list<machine::Register> uses,
                          std::initializer_list<machine::Operand> operands) -> machine::Instruction& {
        auto& i = block->instructions.emplace_back();
        i.opcode = op;
        i.location = jump.location;
        i.inline_site = jump.inline_site;
        i.defs = {to};
        i.uses = uses;
        i.operands = operands;
        return i;
    };
    const auto immediate = [&](Op op, machine::Register to, unsigned n) {
        if (encoding.immediate(op, n)) make(op, to, {key}, {register_operand(key), immediate_operand(n)});
        else {
            const auto value = temp();
            make(Op::Literal, value, {}, {immediate_operand(n)});
            make(op, to, {key, value}, {register_operand(key), register_operand(value)});
        }
    };
    if (table.base) {
        const auto result = temp();
        immediate(Op::Sub, result, static_cast<unsigned>(table.base));
        key = result;
    }
    std::vector<machine::BlockId> destinations;
    for (auto entry : table.entries)
        if (std::ranges::find(destinations, entry) == destinations.end()) destinations.push_back(entry);
    const bool pc_load = !encoding.thumb && goal == OptimizationGoal::Speed;
    // A fallback that merges values needs an ordinary conditional
    // edge for the allocator to split and populate with copies.
    if (pc_load && table.bounded && encoding.immediate(Op::Cmp, static_cast<unsigned>(table.entries.size())) &&
        std::ranges::none_of(f.blocks[table.fallback.value].instructions,
                            [](const auto& i) { return i.opcode == Op::Phi; })) {
        jump.clobbers = {hard(apsr)};
        jump.uses = {key};
        jump.operands.front() = register_operand(key);
        head.instructions.push_back(std::move(jump));
        return;
    }
    if (table.bounded) {
        immediate(Op::Cmp, hard(apsr), static_cast<unsigned>(table.entries.size()));
        machine::Instruction check;
        check.location = jump.location;
        check.uses = {hard(apsr)};
        check.operands = {immediate_operand(Cs)};
        block = &native::checked_dispatch(f, head, table, destinations, std::move(check));
        if (pc_load) table.bounded = false; // The guard is now separate.
    }
    if (pc_load || encoding.table_branch(table.entries.size())) {
        jump.uses = {key};
        jump.operands = {register_operand(key), immediate_operand(index)};
        for (auto id : destinations) jump.operands.push_back(native::block_operand(id.value));
        block->instructions.push_back(std::move(jump));
        return;
    }
    machine::SymbolOperand symbol;
    symbol.name = table_name(module, f, index);
    symbol.jump_table = static_cast<unsigned>(index);
    const auto base = temp();
    const auto dest = temp();
    make(pic ? Op::Relative : Op::Literal, base, {}, {symbol});
    if (encoding.t16) {
        const auto scaled = temp();
        make(Op::Lsl, scaled, {key}, {register_operand(key), immediate_operand(2)});
        make(Op::Ldr, dest, {base, scaled}, {register_operand(base), register_operand(scaled)}).may_load = true;
    } else make(Op::Ldr, dest, {base, key}, {register_operand(base), register_operand(key), immediate_operand(2)}).may_load = true;
    auto address = dest;
    if (pic) {
        address = temp();
        make(Op::Add, address, {base, dest}, {register_operand(base), register_operand(dest)});
    }
    jump.uses = {address};
    jump.operands = {register_operand(address)};
    for (auto id : destinations) jump.operands.push_back(native::block_operand(id.value));
    block->instructions.push_back(std::move(jump));
}

// Whether a floating scalar can arrive in a floating register. Banks
// that only vectors use do not make a hard-float convention.
bool floating_arguments(const AbiEntry& abi) {
    return std::ranges::any_of(abi.rules, [&](const AbiRule& rule) {
        if (!rule.arguments || std::ranges::find(rule.matches, AbiValueKind::Floating) == rule.matches.end()) return false;
        const auto bank = std::ranges::find(abi.banks, rule.bank, &AbiRegisterBank::canonical_name);
        return bank != abi.banks.end() && bank->register_class == "floating";
    });
}

// The wide legalizer adds up to two partial products to the high
// word. Do all of them in the same visit from T16 to ARM state.
bool extend_products(machine::Block& block, const std::vector<unsigned>& uses) {
    auto& code = block.instructions;
    if (std::ranges::none_of(code, [](const auto& i) { return i.opcode == Op::Umull; })) return false;
    std::vector<machine::Instruction> out;
    out.reserve(code.size());
    bool changed = false;
    for (std::size_t j = 0; j < code.size(); ++j) {
        auto& i = code[j];
        if (i.opcode == Op::Umull) {
            while (j + 2 < code.size() && i.uses.size() < 6 && uses[i.defs[1].id] == 1) {
                const auto& mul = code[j + 1];
                const auto& add = code[j + 2];
                if (mul.opcode != Op::Mul || uses[mul.defs[0].id] != 1 ||
                    add.opcode != Op::Add || add.uses.size() != 2 ||
                    !((add.uses[0] == i.defs[1] && add.uses[1] == mul.defs[0]) ||
                      (add.uses[1] == i.defs[1] && add.uses[0] == mul.defs[0])) ||
                    std::ranges::any_of(mul.uses, [&](auto r) {
                        return r.kind != machine::RegisterKind::Virtual || r == i.defs[0] || r == i.defs[1];
                    })) break;
                i.defs[1] = add.defs[0];
                for (auto r : mul.uses) {
                    i.uses.push_back(r);
                    i.operands.push_back(register_operand(r));
                }
                j += 2;
                changed = true;
            }
            if (i.uses.size() > 2) i.opcode = Op::LongProduct;
        }
        out.push_back(std::move(i));
    }
    code.swap(out);
    return changed;
}

// A32 and T32 can fold the first shift into Operand2. A short constant
// multiplier terminates after the last significant byte on ARM7TDMI.
bool scale_words(machine::Function& f, machine::Block& block, const Subtarget& cpu,
                 OptimizationGoal goal, const std::vector<unsigned>& constants, const std::vector<unsigned>& uses,
                 std::vector<unsigned>& depths) {
    using machine::Register;
    const Encoding state(cpu);
    const auto minimum = cpu.latency(*find_instruction_cost(cpu.target(), "mul"));
    const auto maximum = cpu.schedule().empty() ? minimum : cpu.schedule()[2];
    const auto accumulate = cpu.latency(*find_instruction_cost(cpu.target(), "mla"));
    auto& code = block.instructions;
    // Where a loop holds the factor, MLA takes over an addition that alone
    // reads the product.
    const auto added = [&](std::size_t j) {
        const auto product = code[j].defs.front();
        if (state.t16 || product.kind != machine::RegisterKind::Virtual || uses[product.id] != 1 ||
            std::ranges::none_of(std::span(code).subspan(j + 1), [&](const auto& i) {
                return i.opcode == Op::Add && i.uses.size() == 2 && (i.uses[0] == product || i.uses[1] == product);
            })) return false;
        if (depths.empty()) depths = native::loop_depths(f);
        return depths[block.id.value] > 0;
    };
    std::vector<machine::Instruction> out;
    for (std::size_t j = 0; j < code.size(); ++j) {
        auto& i = code[j];
        if (i.opcode == Op::Mul && i.uses[0].kind == machine::RegisterKind::Virtual &&
            i.uses[1].kind == machine::RegisterKind::Virtual) {
            const auto n = constants[i.uses[1].id];
            const auto shift = static_cast<unsigned>(std::countr_zero(n));
            const auto odd = n ? n >> shift : 0;
            const bool sub = std::has_single_bit(odd + 1);
            const bool add = std::has_single_bit(odd - 1);
            const auto count = odd == 1 ? 1U : (state.t16 ? 2U : 1U) + (shift != 0);
            const auto width = static_cast<unsigned>(std::bit_width(std::min(n, ~n)));
            const auto cycles = std::min(maximum, minimum + (width ? (width - 1) / 8 : 0));
            if (n > 1 && (sub || add || odd == 1) &&
                count <= (goal == OptimizationGoal::Speed ? cycles : state.thumb && !state.t16 ? 1U : 2U) &&
                (count + 1 < accumulate || !added(j))) {
                if (out.empty()) {
                    out.reserve(code.size() + 2);
                    std::move(code.begin(), code.begin() + static_cast<std::ptrdiff_t>(j), std::back_inserter(out));
                }
                const auto x = i.uses[0], to = i.defs[0];
                const auto put = [&](Op op, Register dest, Register src, machine::Operand rhs) {
                    auto& word = out.emplace_back();
                    word.location = i.location;
                    word.inline_site = i.inline_site;
                    word.take_debug_place(i);
                    word.opcode = op;
                    word.defs = {dest};
                    word.uses = {src};
                    if (op != Op::Lsl) word.uses.push_back(x);
                    word.operands = {register_operand(src), rhs};
                };
                auto value = x;
                if (odd != 1) {
                    const auto t = native::clone_register(f, x);
                    const auto k = static_cast<unsigned>(std::countr_zero(add ? odd - 1 : odd + 1));
                    put(Op::Lsl, t, x, immediate_operand(k));
                    value = shift ? native::clone_register(f, x) : to;
                    put(add ? Op::Add : Op::Sub, value, t, register_operand(x));
                }
                if (shift) put(Op::Lsl, to, value, immediate_operand(shift));
                continue;
            }
        }
        if (!out.empty()) out.push_back(std::move(i));
    }
    if (out.empty()) return false;
    code.swap(out);
    return true;
}

// Both outputs must feed the same carry chain. Keep the incoming
// accumulator in SSA until allocation can tie it to the result pair.
bool accumulate_products(machine::Block& block, const std::vector<unsigned>& uses,
                         std::vector<const machine::Instruction*>& products,
                         const std::vector<bool>& zero, bool dual) {
    auto& code = block.instructions;
    const auto virt = [&](machine::Register r) {
        return r.kind == machine::RegisterKind::Virtual && r.id < uses.size();
    };
    bool changed = false;
    for (std::size_t j = 0; j < code.size(); ++j) {
        auto& hi = code[j];
        if ((hi.opcode == Op::Smull || hi.opcode == Op::Umull) && virt(hi.defs[0]))
            products[hi.defs[0].id] = &hi;
        if (!j || hi.opcode != Op::Adc || hi.uses.size() != 3) continue;
        auto& lo = code[j - 1];
        if (lo.opcode != Op::Adds || lo.uses.size() != 2) continue;
        for (unsigned n : {1U, 0U}) {
            const auto x = lo.uses[n], y = hi.uses[n];
            if (!virt(x) || !virt(y) || uses[x.id] != 1 || uses[y.id] != 1) continue;
            const auto* mul = products[x.id];
            if (!mul || mul->defs[1] != y) continue;
            auto low = lo.uses[1 - n], high = hi.uses[1 - n];
            if (!virt(low) || !virt(high)) continue;
            auto op = mul->opcode == Op::Smull ? Op::Smlal : Op::Umlal;
            if (mul->opcode == Op::Umlal) {
                // UMAAL adds the two old destination words independently.
                if (!dual || !zero[high.id] || !zero[mul->uses[3].id]) continue;
                high = mul->uses[2];
                op = Op::Umaal;
            }
            // A word add can use a narrower zero-extended value (such as
            // a comparison). Tied operands must have the same mode.
            if (lo.defs[0].mode != low.mode || hi.defs[0].mode != high.mode) continue;
            hi.opcode = op;
            hi.defs = {lo.defs[0], hi.defs[0]};
            hi.uses = {mul->uses[0], mul->uses[1], low, high};
            hi.operands = mul->operands;
            hi.ties = {{0, 2}, {1, 3}};
            if (op == Op::Umlal) products[hi.defs[0].id] = &hi;
            lo = {};
            changed = true;
            break;
        }
    }
    for (const auto& i : code)
        if ((i.opcode == Op::Smull || i.opcode == Op::Umull || i.opcode == Op::Umlal) && virt(i.defs[0]))
            products[i.defs[0].id] = nullptr;
    if (changed) std::erase_if(code, [](const auto& i) {
        return i.kind == InstructionKind::Target && i.opcode.empty();
    });
    return changed;
}

// Match both results before folding a low product into an accumulator.
// An ordinary multiply has the same low bits for either signedness.
bool combine_products(machine::Function& f, const Subtarget& cpu, OptimizationGoal goal) {
    bool changed = false;
    std::vector<unsigned> uses(f.virtual_registers.size());
    for (const auto& block : f.blocks) for (const auto& i : block.instructions)
        for (auto r : i.uses) if (r.kind == machine::RegisterKind::Virtual) ++uses[r.id];
    const Encoding state(cpu);
    std::vector<unsigned> constants(uses.size());
    std::vector<bool> zero(uses.size());
    for (const auto& block : f.blocks) for (const auto& i : block.instructions)
        if ((i.opcode == Op::Mov || i.opcode == Op::Literal) && i.uses.empty() &&
            i.defs[0].kind == machine::RegisterKind::Virtual)
            if (const auto* imm = std::get_if<machine::ImmediateOperand>(&i.operands[0])) {
                constants[i.defs[0].id] = static_cast<unsigned>(imm->value);
                zero[i.defs[0].id] = !imm->value;
            }
    std::vector<const machine::Instruction*> low_products(f.virtual_registers.size());
    std::vector<unsigned> depths;
    for (auto& block : f.blocks) {
        std::map<std::pair<unsigned, unsigned>, machine::Instruction*> products;
        for (auto& i : block.instructions) {
            if (i.opcode != Op::Mul && i.opcode != Op::Umull && i.opcode != Op::Smull) continue;
            if (i.uses[0].kind != machine::RegisterKind::Virtual || i.uses[1].kind != machine::RegisterKind::Virtual ||
                i.uses[0].mode.bits != 32 || i.uses[1].mode.bits != 32) continue;
            auto& prior = products[std::minmax(i.uses[0].id, i.uses[1].id)];
            if (!prior) {
                prior = &i;
                continue;
            }
            if ((prior->opcode == Op::Mul) == (i.opcode == Op::Mul)) continue;
            auto& full = prior->opcode == Op::Mul ? i : *prior;
            if (uses[full.defs[0].id]) continue;
            const auto low = prior->opcode == Op::Mul ? prior->defs[0] : i.defs[0];
            prior->opcode = full.opcode;
            prior->defs = {low, full.defs[1]};
            prior = nullptr;
            i = {};
            changed = true;
        }
        std::erase_if(block.instructions, [](const auto& i) {
            return i.kind == InstructionKind::Target && i.opcode.empty();
        });
        if (state.t16) changed |= extend_products(block, uses);
        changed |= scale_words(f, block, cpu, goal, constants, uses, depths);
        if (state.t16) continue;
        changed |= accumulate_products(block, uses, low_products, zero, Encoding::dsp(cpu));
        for (auto& i : block.instructions) {
            if (i.opcode == Op::Mul && i.defs[0].kind == machine::RegisterKind::Virtual)
                low_products[i.defs[0].id] = &i;
            if (i.opcode != Op::Add || i.uses.size() != 2) continue;
            for (unsigned n : {0U, 1U}) {
                const auto x = i.uses[n];
                if (x.kind != machine::RegisterKind::Virtual || x.id >= uses.size() || uses[x.id] != 1 || !low_products[x.id]) continue;
                const auto& mul = *low_products[x.id];
                const auto acc = i.uses[1 - n];
                i.opcode = Op::Mla;
                i.uses = {mul.uses[0], mul.uses[1], acc};
                i.operands = {mul.operands[0], mul.operands[1], register_operand(acc)};
                changed = true;
                break;
            }
        }
        for (const auto& i : block.instructions)
            if (i.opcode == Op::Mul && i.defs[0].kind == machine::RegisterKind::Virtual)
                low_products[i.defs[0].id] = nullptr;
    }
    return changed;
}

bool phi(const machine::Instruction& i) { return i.opcode == Op::Phi; }

// An unsigned range test rejects both negative words and positive
// overflow. If a sign test then selects the two endpoints and all
// three paths meet in one PHI, USAT implements the entire region.
bool saturate(machine::Function& f) {
    using Block = machine::Block;
    using Id = machine::BlockId;
    const auto arm = [&](Block& b, Condition test, bool truth) -> Block* {
        if (b.instructions.size() < 2) return nullptr;
        const auto& jump = b.instructions.back();
        if (jump.kind != InstructionKind::ConditionalBranch || jump.operands.size() != 3) return nullptr;
        const auto* cc = std::get_if<machine::ImmediateOperand>(&jump.operands[0]);
        if (!cc || (cc->value ^ test) > 1) return nullptr;
        const auto& edge = jump.operands[(cc->value == test) == truth ? 1 : 2];
        return &f.blocks[std::get<machine::BlockOperand>(edge).target.value];
    };
    const auto addressable = [&](Id id) {
        return id == f.entry || std::ranges::any_of(f.labels, [&](const auto& label) { return label.block == id; });
    };
    const auto private_block = [&](const Block& b, Id from) {
        return b.predecessors.size() == 1 && b.predecessors[0] == from && !addressable(b.id);
    };
    const auto leaf = [&](const Block& b, Id from) {
        return private_block(b, from) && b.instructions.size() == 2 &&
               b.instructions.back().kind == InstructionKind::Branch && b.successors.size() == 1;
    };
    const auto immediate = [](const machine::Instruction& i) -> std::optional<unsigned> {
        if (!i.operands.empty())
            if (const auto* n = std::get_if<machine::ImmediateOperand>(&i.operands.back()))
                return static_cast<unsigned>(n->value);
        return {};
    };
    bool changed = false;
    for (auto& head : f.blocks) {
        auto& code = head.instructions;
        auto* sign = arm(head, Hi, true);
        if (!sign || !private_block(*sign, head.id) || sign->instructions.size() != 2) continue;
        auto& cmp = code[code.size() - 2];
        const auto max = immediate(cmp).value_or(~0U);
        if (cmp.opcode != Op::Cmp || cmp.uses.size() != 1 || !max || !std::has_single_bit(max + 1)) continue;
        const auto x = cmp.uses.front();
        const auto& test = sign->instructions.front();
        if (x.kind != machine::RegisterKind::Virtual || x.mode.bits != 32 ||
            test.opcode != Op::Cmp || test.uses != cmp.uses || immediate(test) != 0) continue;
        auto* lo = arm(*sign, Lt, true);
        auto* hi = arm(*sign, Lt, false);
        if (!lo || lo == hi || !leaf(*lo, sign->id) || !leaf(*hi, sign->id) || lo->successors != hi->successors)
            continue;
        auto& join = f.blocks[lo->successors[0].value];
        if (join.id == head.id || addressable(join.id) || join.predecessors.size() != 3 ||
            join.instructions.empty() || !phi(join.instructions[0]) ||
            (join.instructions.size() > 1 && phi(join.instructions[1]))) continue;
        const auto& result = join.instructions.front();
        if (result.uses.size() != 3 || result.operands.size() != 6 || result.defs.size() != 1) continue;
        const auto incoming = [&](Id id, machine::Register r) {
            for (unsigned n = 0; n < 3; ++n)
                if (std::get<machine::BlockOperand>(result.operands[2 * n]).target == id) return result.uses[n] == r;
            return false;
        };
        const auto endpoint = [&](const Block& b, unsigned value) {
            const auto& i = b.instructions[0];
            return (i.opcode == Op::Mov || i.opcode == Op::Literal) && i.uses.empty() && immediate(i) == value &&
                   i.defs.size() == 1 && incoming(b.id, i.defs.front());
        };
        if (!endpoint(*lo, 0) || !endpoint(*hi, max)) continue;
        auto* inside = arm(head, Hi, false);
        if (inside == &join) {
            if (!incoming(head.id, x)) continue;
        } else {
            if (!leaf(*inside, head.id) || inside->successors != lo->successors) continue;
            const auto& copy = inside->instructions.front();
            if (!native::plain_copy(copy) || copy.uses.front() != x || !incoming(inside->id, copy.defs.front()))
                continue;
        }
        // An immediate arithmetic right shift can feed the saturator
        // directly. Dead-value elimination drops it if no other use remains.
        cmp.opcode = Op::Usat;
        cmp.defs = result.defs;
        cmp.operands = {immediate_operand(static_cast<std::uint64_t>(std::countr_one(max))), register_operand(x)};
        for (auto n = code.size() - 2; n > 0; --n) {
            const auto& shift = code[n - 1];
            if (shift.defs != cmp.uses) continue;
            const auto amount = immediate(shift).value_or(0);
            if (shift.opcode == Op::Asr && shift.uses.size() == 1 && amount && amount < 32) {
                cmp.uses = shift.uses;
                cmp.operands[1] = register_operand(shift.uses[0]);
                cmp.operands.push_back(immediate_operand(amount));
            }
            break;
        }
        join.instructions.erase(join.instructions.begin());
        join.predecessors = {head.id};
        head.successors = {join.id};
        head.prediction.reset();
        auto& jump = code.back();
        jump.kind = InstructionKind::Branch;
        jump.uses.clear();
        jump.operands = {machine::BlockOperand{join.id}};
        for (auto* b : {sign, lo, hi, inside}) {
            if (b == &join) continue;
            machine::Instruction dead;
            dead.kind = InstructionKind::Unreachable;
            dead.location = b->location;
            b->instructions = {std::move(dead)};
            b->predecessors.clear();
            b->successors.clear();
            b->prediction.reset();
            b->reachable = false;
        }
        changed = true;
    }
    return changed;
}

bool fold_offsets(machine::Function& f, bool updates, Encoding encoding) {
    const auto delta = [](const machine::Instruction& i) -> std::optional<unsigned> {
        if (i.opcode != Op::Add && i.opcode != Op::Sub) return {};
        const auto n = static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands.back()).value);
        return i.opcode == Op::Add ? n : -n;
    };
    const auto displaced = [](const machine::Instruction& i) {
        const auto base = i.may_store ? 1U : 0U;
        return memory(opcode(i.opcode)) && i.uses.size() == base + 1 &&
               i.operands.size() == base + 2 && std::holds_alternative<machine::ImmediateOperand>(i.operands.back());
    };
    bool changed = native::fold_word_offsets(f, delta, displaced, [&](const auto& i, auto n) {
        return encoding.displacement(opcode(i.opcode), n);
    });
    changed |= native::join_word_steps(f, delta, [&](auto& i, auto base, unsigned n) {
        if (!n) {
            i.uses[0] = base;
            native::replace_with_copy(i);
            return true;
        }
        const bool add = encoding.immediate(Op::Add, n);
        if (!add && !encoding.immediate(Op::Sub, 0U - n)) return false;
        i.opcode = add ? Op::Add : Op::Sub;
        i.uses[0] = base;
        i.operands = {register_operand(base), immediate_operand(add ? n : 0U - n)};
        return true;
    });
    if (!updates) return changed;
    return native::sink_steps(f, phi, [&](const auto& i) { return delta(i).has_value(); }) || changed;
}

// A mask or a zero extension often gives a wide selector a constant
// upper word. Its definition can precede the whole chain of tests. Match
// constants across blocks while the virtual registers are still in SSA.
bool narrow_comparisons(machine::Function& f, Encoding state) {
    const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
    std::vector<std::optional<unsigned>> constants(f.virtual_registers.size());
    for (const auto& b : f.blocks) for (const auto& i : b.instructions)
        if (i.opcode == Op::Mov && i.defs.size() == 1 && virt(i.defs[0]) && i.uses.empty() && i.operands.size() == 1)
            if (const auto* n = std::get_if<machine::ImmediateOperand>(&i.operands.front()))
                constants[i.defs[0].id] = static_cast<unsigned>(n->value);
    bool changed = false;
    for (auto& b : f.blocks) {
        auto& code = b.instructions;
        for (std::size_t k = 0; k < code.size(); ++k) {
            auto& i = code[k];
            if (i.opcode != Op::Cmp || i.uses.size() != 2 || i.operands.size() != 2 || !virt(i.uses[1])) continue;
            const auto n = constants[i.uses[1].id];
            if (k + 1 < code.size() && code[k + 1].opcode == Op::CmpEq && virt(i.uses[0]) &&
                (i.uses[0] == i.uses[1] || (n && constants[i.uses[0].id] == n))) {
                i = {};
                code[k + 1].opcode = Op::Cmp;
                code[k + 1].uses.pop_back();
                changed = true;
            } else if (n && state.immediate(Op::Cmp, *n)) {
                i.operands[1] = immediate_operand(*n);
                i.uses.pop_back();
                changed = true;
            }
        }
        std::erase_if(code, [](const auto& i) { return i.kind == InstructionKind::Target && i.opcode.empty(); });
    }
    return changed;
}

// Track the original word through copies and PHIs. Look at extensions
// before operand folding can turn one into a rotated lane extraction.
bool redundant_extensions(machine::Function& f) {
    using native::KnownBits;
    const auto amount = [](const machine::Instruction& i) -> unsigned {
        if (i.uses.size() == 1 && i.operands.size() == 2)
            if (const auto* shift = std::get_if<machine::ImmediateOperand>(&i.operands[1]))
                return static_cast<unsigned>(shift->value);
        return 0;
    };
    const auto immediate = [](const machine::Instruction& i) -> std::optional<std::uint32_t> {
        if (i.uses.size() != 1 || i.operands.size() != 2) return {};
        const auto* imm = std::get_if<machine::ImmediateOperand>(&i.operands[1]);
        return imm ? std::optional{static_cast<std::uint32_t>(imm->value)} : std::nullopt;
    };
    const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
    std::vector<const machine::Instruction*> left(f.virtual_registers.size());
    for (const auto& b : f.blocks) for (const auto& i : b.instructions)
        if (i.opcode == Op::Lsl && i.defs.size() == 1 && virt(i.defs[0]) && amount(i))
            left[i.defs[0].id] = &i;
    const auto known = native::known_bits(f, Op::Phi, [&](const auto& i, const auto& input) -> KnownBits {
        const auto source = [&](unsigned n) {
            return n < i.uses.size() && virt(i.uses[n]) ? input[i.uses[n].id] : KnownBits{};
        };
        const auto width = [](unsigned n) { return KnownBits{n, n < 32 ? n + 1 : 64}; };
        if (native::plain_copy(i)) return source(0);
        switch (opcode(i.opcode)) {
        case Op::Mov: case Op::Literal:
            if (i.uses.empty() && i.operands.size() == 1 && !i.patch)
                if (const auto* imm = std::get_if<machine::ImmediateOperand>(&i.operands[0]))
                    return width(32U - static_cast<unsigned>(std::countl_zero(static_cast<unsigned>(imm->value))));
            break;
        case Op::Boolean: return width(1);
        case Op::Uxtb: case Op::Ldrb: return width(8);
        case Op::Uxth: case Op::Ldrh: return width(16);
        case Op::Sxtb: case Op::Ldrsb: return {32, 8};
        case Op::Sxth: case Op::Ldrsh: return {32, 16};
        case Op::Lsr: return width(32 - amount(i));
        case Op::Asr: return {32, 32 - amount(i)};
        case Op::And:
            if (const auto mask = immediate(i)) return width(std::min(source(0).zero, static_cast<unsigned>(std::bit_width(*mask))));
            return width(std::min(source(0).zero, source(1).zero));
        case Op::Orr: case Op::Eor: return width(std::max(source(0).zero, source(1).zero));
        default: break;
        }
        return {};
    });
    bool changed = false;
    for (auto& b : f.blocks) for (auto& i : b.instructions) {
        if (i.uses.size() != 1 || !virt(i.uses[0]) || i.defs.size() != 1 || !virt(i.defs[0])) continue;
        auto from = i.uses[0];
        const auto op = opcode(i.opcode);
        unsigned bits;
        if (op == Op::Lsr || op == Op::Asr) {
            const auto* shift = left[from.id];
            if (!shift || amount(i) != amount(*shift) || !virt(shift->uses[0])) continue;
            bits = 32 - amount(i);
            from = shift->uses[0];
        } else if (op == Op::Uxtb || op == Op::Sxtb) bits = 8;
        else if (op == Op::Uxth || op == Op::Sxth) bits = 16;
        else if (const auto mask = op == Op::And ? immediate(i) : std::nullopt; mask && !(*mask & (*mask + 1)))
            bits = static_cast<unsigned>(std::bit_width(*mask));
        else continue;
        const bool sign = op == Op::Asr || op == Op::Sxtb || op == Op::Sxth;
        if ((sign ? known[from.id].sign : known[from.id].zero) > bits) continue;
        i.uses[0] = from;
        native::replace_with_copy(i);
        changed = true;
    }
    return changed;
}

// Scalarized record pieces can take a round trip through the core
// bank. VMOV transfers the bits unchanged, even for signaling NaNs.
// Bypass the intermediate word before matching floating products.
bool bypass_bank_moves(machine::Function& f) {
    const auto word = [](auto r) { return r.kind == machine::RegisterKind::Virtual && r.mode.bits == 32; };
    const auto move = [&](const auto& i) {
        return i.opcode == Op::Vmov && i.defs.size() == 1 && i.uses.size() == 1 &&
               word(i.defs[0]) && word(i.uses[0]);
    };
    std::vector<const machine::Instruction*> moves(f.virtual_registers.size());
    bool changed = false;
    for (auto& block : f.blocks) {
        for (auto& i : block.instructions) {
            if (!move(i)) continue;
            if (const auto* prev = moves[i.uses[0].id]) {
                i.uses[0] = prev->uses[0];
                native::replace_with_copy(i);
                changed = true;
            } else moves[i.defs[0].id] = &i;
        }
        for (const auto& i : block.instructions)
            if (move(i)) moves[i.defs[0].id] = nullptr;
    }
    return changed;
}

// Peeling can leave an unsigned load in the loop header and its
// extension on a later edge. The core register already contains all
// 32 bits of the result. Match across blocks before allocating copies.
bool folded_extensions(machine::Function& f) {
    // Restrict the extra copy pass to functions that actually formed
    // packed accesses. It can disturb scalar allocation on its own.
    if (std::ranges::none_of(f.blocks, [](const auto& block) {
            return std::ranges::any_of(block.instructions, [](const auto& i) {
                return i.opcode == Op::Nload || i.opcode == Op::Nstore;
            });
        })) return false;
    std::vector<unsigned> widths(f.virtual_registers.size());
    const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
    for (const auto& b : f.blocks) for (const auto& i : b.instructions) {
        if (i.defs.size() != 1 || !virt(i.defs[0])) continue;
        if (i.opcode == Op::Ldrb) widths[i.defs[0].id] = 8;
        if (i.opcode == Op::Ldrh) widths[i.defs[0].id] = 16;
    }
    bool changed = false;
    for (auto& b : f.blocks) for (auto& i : b.instructions) {
        if ((i.opcode != Op::Uxtb && i.opcode != Op::Uxth) || i.uses.size() != 1 ||
            i.operands.size() != 1 || !virt(i.uses[0])) continue;
        const auto width = widths[i.uses[0].id];
        if (!width || (width > 8 && i.opcode == Op::Uxtb)) continue;
        i.kind = machine::InstructionKind::Copy;
        i.opcode = {};
        i.operands.clear();
        changed = true;
    }
    return changed;
}

// Expose immediate operands and extending loads after the two halves
// of a wide operation have become ordinary word definitions.
bool fold_words(machine::Function& f, Encoding state, bool indexed) {
    const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
    std::vector<unsigned> uses(f.virtual_registers.size());
    for (const auto& b : f.blocks) for (const auto& i : b.instructions)
        for (auto r : i.uses) if (virt(r)) ++uses[r.id];
    std::vector<machine::Instruction*> defs(uses.size());
    const auto unique = [&](auto r) -> machine::Instruction* {
        return virt(r) && uses[r.id] == 1 ? defs[r.id] : nullptr;
    };
    std::vector<bool> repurposed(state.t16 && indexed ? uses.size() : 0);
    const auto literal = [&](machine::Register r) -> const machine::Operand* {
        const auto* def = virt(r) ? defs[r.id] : nullptr;
        if (!def || def->opcode != Op::Literal || def->patch || def->operands.size() != 1) return nullptr;
        return &def->operands[0];
    };
    // Use the relocation for the bias in table[index + bias]. Keep
    // the scaled index for the register-offset transfer.
    const auto biased = [&](machine::Instruction& sum) -> const machine::Instruction* {
        const auto* delta = literal(sum.uses[1]);
        if (sum.patch || !delta || !std::holds_alternative<machine::ImmediateOperand>(*delta)) return nullptr;
        const auto* addr = defs[sum.uses[0].id];
        if (!addr || addr->opcode != Op::Add || addr->uses.size() != 2 || addr->operands.size() != 2 ||
            !virt(addr->uses[1]) || addr->patch) return nullptr;
        const auto* base = literal(addr->uses[0]);
        if (!base || !std::holds_alternative<machine::SymbolOperand>(*base)) return nullptr;
        auto symbol = std::get<machine::SymbolOperand>(*base);
        if (!symbol.object || symbol.patch_cell || symbol.is_function || symbol.jump_table) return nullptr;
        symbol.addend = static_cast<std::int32_t>(static_cast<unsigned>(symbol.addend) +
            static_cast<unsigned>(std::get<machine::ImmediateOperand>(*delta).value));
        repurposed[sum.defs[0].id] = true;
        sum.opcode = Op::Literal;
        sum.operands = {std::move(symbol)};
        sum.uses.clear();
        return addr;
    };
    bool changed = false;
    for (auto& b : f.blocks) {
        machine::Instruction* prev = nullptr;
        for (auto& i : b.instructions) {
            // The upper halves of a wide compare can coincide after
            // propagation, e.g. a masked value compared with zero.
            if (i.opcode == Op::CmpEq && prev && prev->opcode == Op::Cmp &&
                prev->uses.size() == 2 && prev->uses[0] == prev->uses[1] && prev->operands.size() == 2) {
                *prev = {};
                i.opcode = Op::Cmp;
                i.uses.pop_back();
                changed = true;
            }
            // A word pair often materializes zero for the carry or
            // comparison. Keep the carry input after removing Operand2.
            const auto op = opcode(i.opcode);
            if ((op == Op::Cmp || op == Op::CmpEq || op == Op::Adds || op == Op::Subs ||
                 op == Op::Adc || op == Op::Sbc || op == Op::Sbcs) && i.operands.size() == 2 && i.uses.size() >= 2 &&
                i.uses[0] != i.uses[1] && virt(i.uses[1])) {
                const auto* c = defs[i.uses[1].id];
                if (c && c->opcode == Op::Mov && c->uses.empty()) {
                    const auto value = static_cast<unsigned>(std::get<machine::ImmediateOperand>(c->operands[0]).value);
                    const auto form = op == Op::Adds ? Op::Add : op == Op::Subs ? Op::Sub :
                                      op == Op::Sbcs ? Op::Sbc : op == Op::CmpEq ? Op::Cmp : op;
                    if (state.immediate(form, value)) {
                        i.operands[1] = immediate_operand(value);
                        i.uses.erase(i.uses.begin() + 1);
                        changed = true;
                    }
                }
            }
            // Thumb-1 has no scaled transfer. Fold just the final add
            // of a scaled address, retaining the shift as the index.
            if (state.t16 && indexed && memory(op) && op != Op::Vldr && op != Op::Vstr) {
                // STRB and STRH already discard high bits. This also
                // saves the register holding a mask on older cores.
                if (op == Op::Strb || op == Op::Strh) {
                    const auto* cut = unique(i.uses.front());
                    if (cut && !cut->uses.empty() && virt(cut->uses[0])) {
                        bool redundant = cut->opcode == Op::Uxth || cut->opcode == Op::Sxth ||
                            (op == Op::Strb && (cut->opcode == Op::Uxtb || cut->opcode == Op::Sxtb));
                        if (cut->opcode == Op::And && cut->uses.size() == 2 && virt(cut->uses[1])) {
                            const auto* mask = defs[cut->uses[1].id];
                            if (mask && mask->opcode == Op::Mov && mask->uses.empty()) {
                                const auto bits = op == Op::Strb ? 255U : 65535U;
                                redundant = (std::get<machine::ImmediateOperand>(mask->operands[0]).value & bits) == bits;
                            }
                        }
                        if (redundant) {
                            i.uses[0] = cut->uses[0];
                            i.operands[0] = cut->operands[0];
                            changed = true;
                        }
                    }
                }
                const unsigned base = i.may_store ? 1 : 0;
                if (i.uses.size() == base + 1 && i.operands.size() == base + 2) {
                    const auto* off = std::get_if<machine::ImmediateOperand>(&i.operands.back());
                    auto* sum = unique(i.uses[base]);
                    if (off && !off->value && sum && sum->opcode == Op::Add && sum->uses.size() == 2 &&
                        virt(sum->uses[0]) && virt(sum->uses[1]) && sum->operands.size() == 2) {
                        if (const auto* addr = biased(*sum)) {
                            i.uses.push_back(addr->uses[1]);
                            i.operands.back() = addr->operands[1];
                        } else {
                            i.uses[base] = sum->uses[0];
                            i.uses.push_back(sum->uses[1]);
                            i.operands[base] = sum->operands[0];
                            i.operands.back() = sum->operands[1];
                        }
                        changed = true;
                    }
                }
            }
            prev = &i;
            if (i.defs.size() != 1 || !virt(i.defs[0])) continue;
            defs[i.defs[0].id] = &i;
            if (i.uses.size() != 1) continue;
            // (x & (2^n - 1)) << k is two shifts when k < 32 - n.
            // A literal mask would need a third instruction and a register.
            if (state.t16 && indexed && op == Op::Lsl && !i.patch && i.operands.size() == 2 &&
                std::holds_alternative<machine::ImmediateOperand>(i.operands.back())) {
                auto* cut = unique(i.uses[0]);
                if (cut && cut->opcode == Op::And && cut->uses.size() == 2 && cut->operands.size() == 2 && !cut->patch) {
                    const auto* mask = literal(cut->uses[1]);
                    const auto* bits = mask ? std::get_if<machine::ImmediateOperand>(mask) : nullptr;
                    const auto n = bits ? static_cast<unsigned>(bits->value) : 0;
                    const auto k = std::get<machine::ImmediateOperand>(i.operands.back()).value;
                    const auto shift = static_cast<unsigned>(std::countl_zero(n));
                    if (n && std::has_single_bit(n + 1) && k && k < shift) {
                        repurposed[cut->defs[0].id] = true;
                        cut->opcode = Op::Lsl;
                        cut->uses.pop_back();
                        cut->operands.back() = immediate_operand(shift);
                        i.opcode = Op::Lsr;
                        i.operands.back() = immediate_operand(shift - k);
                        changed = true;
                    }
                }
            }
            const bool extend = state.t16 && indexed && (op == Op::Sxtb || op == Op::Sxth);
            if (!extend && op != Op::Asr && op != Op::Lsr) continue;
            auto* left = extend ? nullptr : unique(i.uses[0]);
            if (!extend && (!left || left->opcode != Op::Lsl || left->uses.size() != 1)) continue;
            auto* load = unique(left ? left->uses[0] : i.uses[0]);
            if (!load || (load->opcode != Op::Ldrb && load->opcode != Op::Ldrh)) continue;
            const unsigned bytes = load->opcode == Op::Ldrb ? 1 : 2;
            const auto shift = [=](const auto& insn) {
                return std::get<machine::ImmediateOperand>(insn.operands.back()).value == 32 - 8 * bytes;
            };
            if (extend ? (bytes == 1) != (op == Op::Sxtb) : !shift(i) || !shift(*left)) continue;
            if (extend || op == Op::Asr) {
                const auto signed_load = access(true, bytes, true);
                if (load->operands.size() != 2) continue;
                if (auto* imm = std::get_if<machine::ImmediateOperand>(&load->operands[1]))
                    if (!state.displacement(signed_load, static_cast<std::int32_t>(imm->value))) continue;
                load->opcode = signed_load;
            }
            defs[load->defs[0].id] = nullptr;
            load->defs = i.defs;
            if (left) {
                defs[left->defs[0].id] = nullptr;
                *left = {};
            }
            i = {};
            changed = true;
        }
        for (const auto& i : b.instructions)
            if (i.defs.size() == 1 && virt(i.defs[0])) defs[i.defs[0].id] = nullptr;
        std::erase_if(b.instructions, [](const auto& i) {
            return i.kind == InstructionKind::Target && i.opcode.empty();
        });
    }
    if (!repurposed.empty()) native::discard_debug_values(f, repurposed);
    return changed;
}

enum class Pass { Copies, Expressions, Products, Offsets, Operands, Dead, Saturation, Tables, Flags, Constants };
using Stage = native::MachineStage;
constexpr native::MachinePassInfo passes[] = {
    {Pass::Copies, Stage::Canonicalization, "propagate-copies"},
    {Pass::Expressions, Stage::Canonicalization, "eliminate-redundant-expressions"},
    {Pass::Products, Stage::Canonicalization, "combine-products"},
    {Pass::Offsets, Stage::Canonicalization, "fold-address-offsets"},
    {Pass::Operands, Stage::Canonicalization, "fold-shifter-operands"},
    {Pass::Dead, Stage::Canonicalization, "eliminate-dead-machine-values"},
    {Pass::Saturation, Stage::ControlFlow, "select-unsigned-saturation"},
    {Pass::Tables, Stage::ControlFlow, "form-jump-tables"},
    {Pass::Flags, Stage::ControlFlow, "reuse-branch-flags"},
    {Pass::Constants, Stage::ControlFlow, "hoist-loop-constants"},
};

// Extract a field and test it. The shift that puts it on top serves a test
// that is alone, a mask that is an immediate also other readers of a low byte.
bool test_field(machine::Instruction& i, Encoding encoding, bool alone) {
    const auto value = [&](std::size_t n) {
        return static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands[n]).value);
    };
    const bool word = i.opcode == Op::Uxth, field = i.opcode == Op::Ubfx;
    if ((!word && !field && i.opcode != Op::Uxtb) || i.uses.size() != 1 || i.operands.size() != (field ? 3U : 1U)) return false;
    const auto first = field ? value(1) : 0, width = field ? value(2) : word ? 16 : 8;
    const auto mask = (~0U >> (32 - width)) << first;
    if (alone ? first && !encoding.modified(mask) : i.opcode != Op::Uxtb) return false;
    const bool shift = alone && !first;
    i.opcode = shift ? Op::Lsls : Op::Ands;
    i.operands.resize(1);
    i.operands.push_back(immediate_operand(shift ? 32 - width : mask));
    return true;
}

bool reads_flags(const machine::Instruction& i) {
    return std::ranges::find(i.uses, hard(apsr)) != i.uses.end();
}

bool writes_flags(const machine::Instruction& i) {
    return i.kind == InstructionKind::Call || i.opcode == Op::Builtin || !i.clobbers.empty() ||
           std::ranges::find(i.defs, hard(apsr)) != i.defs.end();
}

machine::ImmediateOperand* flag_condition(machine::Instruction& i) {
    if (i.condition_predicate.valid()) return nullptr;
    if (i.kind == InstructionKind::ConditionalBranch)
        return std::get_if<machine::ImmediateOperand>(&i.operands.front());
    if (i.opcode == Op::Select || i.opcode == Op::Boolean)
        return std::get_if<machine::ImmediateOperand>(&i.operands.back());
    return nullptr;
}

// CMP sum,addend sets C for no wrap, the opposite of ADDS. Only
// CC and CS depend on C alone. SUBS gives exactly CMP's flags.
bool carry_flags(machine::Function& f, Encoding encoding) {
    const auto word = [](machine::Register r) {
        return r.kind == machine::RegisterKind::Virtual && r.mode.bits == 32;
    };
    std::optional<native::MachineLiveness> live;
    std::vector<machine::ImmediateOperand*> readers;
    const auto invert_carry = [&](machine::Block& block, std::size_t at) {
        readers.clear();
        auto& code = block.instructions;
        for (; at < code.size(); ++at) {
            auto& i = code[at];
            // ADCS and SBCS read the old C before replacing it.
            if (reads_flags(i)) {
                auto* cc = flag_condition(i);
                if (!cc || (cc->value != Cs && cc->value != Cc)) return false;
                readers.push_back(cc);
            }
            if (writes_flags(i)) break;
        }
        if (readers.empty()) return false;
        if (at == code.size()) {
            if (!live) live = native::unit_liveness(f, fpscr + 1, phi);
            if (live->blocks[live->index(block.id)].out.contains(apsr)) return false;
        }
        for (auto* cc : readers) cc->value ^= 1;
        return true;
    };
    bool changed = false;
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        for (std::size_t k = 1; k < code.size(); ++k) {
            const auto& cmp = code[k];
            if (cmp.opcode != Op::Cmp || cmp.patch || cmp.condition_predicate.valid() ||
                cmp.defs.size() != 1 || cmp.defs[0] != hard(apsr) || cmp.operands.size() != 2 ||
                !std::ranges::all_of(cmp.uses, word)) continue;
            for (auto n = k; n && k - n < 6;) {
                auto& op = code[--n];
                if (op.patch || op.condition_predicate.valid() || reads_flags(op) || writes_flags(op) ||
                    (op.kind != InstructionKind::Target && op.kind != InstructionKind::Copy)) break;
                // Thumb-1 arithmetic and immediate moves will set flags
                // when constrained to low registers before allocation.
                if (encoding.t16 && (memory(opcode(op.opcode)) || op.kind == InstructionKind::Copy ||
                    (op.opcode == Op::Mov && !op.uses.empty()))) continue;
                const bool add = op.opcode == Op::Add && op.defs.size() == 1 && op.operands.size() == 2 &&
                    cmp.operands[0] == register_operand(op.defs[0]) &&
                    (cmp.operands[1] == op.operands[0] || cmp.operands[1] == op.operands[1]);
                if (!add && !(op.opcode == Op::Sub && op.operands == cmp.operands)) {
                    if (encoding.t16) break;
                    continue;
                }
                const auto form = flag_setting(op, encoding);
                if (!form || op.defs.size() != 1 || !word(op.defs[0]) || !std::ranges::all_of(op.uses, word) ||
                    (add && !invert_carry(block, k + 1))) break;
                op.opcode = *form;
                op.defs.push_back(hard(apsr));
                code.erase(code.begin() + static_cast<std::ptrdiff_t>(k--));
                changed = true;
                break;
            }
        }
    }
    return changed;
}

// A comparison with zero reads the sign and zero of a word that the block
// computed before. The flag-setting form of that operation serves every
// reader: the comparison clears V, so less is minus, and greater or equal
// plus. After SBC the sign is that of the whole difference of two pairs.
bool value_flags(machine::Function& f, Encoding encoding, bool compact) {
    const auto flags = hard(apsr);
    std::vector<unsigned> uses(f.virtual_registers.size());
    for (const auto& b : f.blocks) for (const auto& i : b.instructions)
        for (auto r : i.uses) if (r.kind == machine::RegisterKind::Virtual) ++uses[r.id];
    bool changed = false;
    // Registers that a test alone reads now hold something else than the value.
    std::vector<bool> shifted(f.virtual_registers.size());
    std::vector<machine::ImmediateOperand*> tests;
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        for (std::size_t k = 1; k < code.size(); ++k) {
            auto& test = code[k];
            // Two tests of the same condition code can share its
            // materialization. For AND compare the second pair only
            // on success, for OR only on failure. In the skipped case
            // the first comparison already gives the desired flags.
            if ((test.opcode == Op::And || test.opcode == Op::Orr) && k >= 4 &&
                test.uses.size() == 2 && test.operands.size() == 2 && test.defs.size() == 1 &&
                !test.patch && !test.condition_predicate.valid()) {
                const auto& a = code[k - 3];
                auto& compare = code[k - 2];
                const auto& b = code[k - 1];
                const auto predicate = [&](const machine::Instruction& i) {
                    return i.opcode == Op::Boolean && i.defs.size() == 1 &&
                           i.defs[0].kind == machine::RegisterKind::Virtual && uses[i.defs[0].id] == 1 &&
                           i.operands.size() == 1 && !i.patch && !i.condition_predicate.valid();
                };
                if (code[k - 4].opcode != Op::Cmp || !predicate(a) || !predicate(b) ||
                    compare.opcode != Op::Cmp || compare.condition_predicate.valid() ||
                    compare.patch || reads_flags(compare) ||
                    !((a.defs[0] == test.uses[0] && b.defs[0] == test.uses[1]) ||
                      (a.defs[0] == test.uses[1] && b.defs[0] == test.uses[0]))) continue;
                const auto cc = std::get<machine::ImmediateOperand>(a.operands[0]).value;
                if (cc != std::get<machine::ImmediateOperand>(b.operands[0]).value) continue;
                // A later select may also read the second comparison.
                auto n = k + 1;
                while (n < code.size() && !writes_flags(code[n]) && !reads_flags(code[n])) ++n;
                if (n < code.size() && reads_flags(code[n])) continue;
                const auto guard = static_cast<unsigned>(cc) ^ (test.opcode == Op::Orr);
                compare.condition_predicate = machine::TargetOpcodeId{static_cast<unsigned>(Op::IfEq) + guard};
                compare.uses.push_back(flags);
                shifted[a.defs[0].id] = shifted[b.defs[0].id] = true;
                test.opcode = Op::Boolean;
                test.operands = b.operands;
                test.uses = b.uses;
                code.erase(code.begin() + static_cast<std::ptrdiff_t>(k - 1));
                code.erase(code.begin() + static_cast<std::ptrdiff_t>(k - 3));
                k -= 2;
                changed = true;
                continue;
            }
            if (test.opcode == Op::Cmp) {
                const auto* imm = std::get_if<machine::ImmediateOperand>(&test.operands[1]);
                if (test.uses.size() != 1 || !imm || imm->value) continue;
            } else if (test.opcode != Op::Tst || test.uses.size() != 2 || test.uses[0] != test.uses[1]) continue;
            const auto input = test.uses.front();
            if (input.kind != machine::RegisterKind::Virtual || input.mode.bits != 32) continue;
            std::size_t n = k;
            while (n && std::ranges::find(code[n - 1].defs, input) == code[n - 1].defs.end() &&
                   !reads_flags(code[n - 1]) && !writes_flags(code[n - 1])) --n;
            if (!n) continue;
            auto& source = code[n - 1];
            if (source.defs.size() != 1 || source.defs.front() != input || !source.clobbers.empty()) continue;
            auto field = source;
            const bool alone = uses[input.id] == test.uses.size();
            const bool narrow = (alone || !compact) && test_field(field, encoding, alone);
            const auto form = narrow ? std::nullopt : flag_setting(source, encoding);
            if (!form && !narrow) continue;
            tests.clear();
            bool sign = false, known = true;
            for (auto j = k + 1; known && j < code.size(); ++j) {
                auto& reader = code[j];
                if (reads_flags(reader)) {
                    auto* cc = flag_condition(reader);
                    known = cc && (cc->value <= Ne || cc->value == Lt || cc->value == Ge);
                    if (known) {
                        sign |= cc->value > Ne;
                        tests.push_back(cc);
                    }
                }
                if (writes_flags(reader)) break;
            }
            // Size goals test a masked field by a shift; see branch_flags.
            if (!known || tests.empty() || (narrow && alone && sign) ||
                (compact && !sign && source.opcode == Op::And)) continue;
            for (auto* cc : tests)
                if (cc->value > Ne) cc->value = cc->value == Lt ? Mi : Pl;
            if (narrow) source = std::move(field);
            else source.opcode = *form;
            shifted[input.id] = narrow && alone;
            source.defs.push_back(flags);
            code.erase(code.begin() + static_cast<std::ptrdiff_t>(k--));
            changed = true;
        }
    }
    native::discard_debug_values(f, shifted);
    return changed;
}

// Move the branch's Z definition back to the operation producing the
// tested word. Neither carry chains nor other flag consumers may intervene.
bool branch_flags(machine::Function& f, Encoding encoding, bool compact) {
    std::vector<unsigned> uses;
    if (compact) {
        uses.resize(f.virtual_registers.size());
        for (const auto& b : f.blocks) for (const auto& i : b.instructions)
            for (auto r : i.uses) if (r.kind == machine::RegisterKind::Virtual) ++uses[r.id];
    }
    bool changed = false, folded_boolean = false;
    std::vector<bool> shifted(f.virtual_registers.size());
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        if (code.size() < 3 || code.back().kind != InstructionKind::ConditionalBranch ||
            std::get<machine::ImmediateOperand>(code.back().operands[0]).value > Ne) continue;
        const auto& test = code[code.size() - 2];
        if (test.opcode == Op::Cmp) {
            if (test.uses.size() != 1 || std::get<machine::ImmediateOperand>(test.operands[1]).value) continue;
        } else if (test.opcode != Op::Tst || test.uses[0] != test.uses[1]) continue;
        const auto input = test.uses.front();
        if (input.kind != machine::RegisterKind::Virtual) continue;
        if (encoding.t16) {
            if (input.mode.bits != 32) continue;
            auto& def = code[code.size() - 3];
            if (def.defs.size() != 1 || def.defs[0] != input ||
                (def.opcode != Op::Lsl && def.opcode != Op::Lsr && def.opcode != Op::Asr &&
                 def.opcode != Op::Add && def.opcode != Op::Sub && def.opcode != Op::And)) continue;
            def.defs.push_back(hard(apsr));
            code.erase(code.end() - 2);
            changed = true;
            continue;
        }
        // A hint may widen a Boolean before testing it. Both copies
        // and masks retaining bit zero preserve 0 and 1 without writing
        // flags, so branch on the condition that produced the Boolean.
        auto value = input;
        auto pos = code.size() - 2;
        while (pos) {
            const auto& i = code[pos - 1];
            if (i.defs.size() != 1 || i.defs.front() != value || i.uses.size() != 1 ||
                i.uses.front().kind != machine::RegisterKind::Virtual) break;
            if (i.kind != InstructionKind::Copy &&
                !(i.opcode == Op::And && (std::get<machine::ImmediateOperand>(i.operands.back()).value & 1))) break;
            value = i.uses.front();
            --pos;
        }
        if (pos && code[pos - 1].opcode == Op::Boolean && code[pos - 1].defs.front() == value) {
            auto& condition = std::get<machine::ImmediateOperand>(code.back().operands[0]).value;
            const auto original = std::get<machine::ImmediateOperand>(code[pos - 1].operands.back()).value;
            condition = original ^ (condition == Eq);
            code.erase(code.end() - 2);
            folded_boolean = true;
            continue;
        }
        if (input.mode.bits != 32) continue;
        for (auto n = code.size() - 2; n; --n) {
            auto& i = code[n - 1];
            if (i.opcode == Op::Phi || reads_flags(i) || writes_flags(i)) break;
            if (i.defs.size() != 1 || i.defs.front() != input) continue;
            // ADDW and SUBW have no flag-setting form.
            if ((i.opcode == Op::Add || i.opcode == Op::Sub) && i.uses.size() == 1 &&
                !encoding.modified(static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands[1]).value)))
                continue;
            switch (opcode(i.opcode)) {
            case Op::And: {
                i.opcode = Op::Ands;
                // Test a low field with Z, or shift an isolated bit
                // into N. Only the branch may read this result.
                if (!compact || i.uses.size() != 1 || i.operands.size() != 2 ||
                    uses[input.id] != test.uses.size()) break;
                const auto mask = static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands[1]).value);
                const auto shift = static_cast<unsigned>(std::countl_zero(mask));
                if (!mask || !shift) break;
                if (!std::has_single_bit(mask + 1)) {
                    if (!std::has_single_bit(mask)) break;
                    auto& cc = std::get<machine::ImmediateOperand>(code.back().operands[0]).value;
                    cc = cc == Eq ? Pl : Mi;
                }
                i.opcode = Op::Lsls;
                i.operands[1] = immediate_operand(shift);
                shifted[input.id] = true;
                break;
            }
            case Op::Sub: i.opcode = Op::Subs; break;
            case Op::Add: i.opcode = Op::Adds; break;
            case Op::Orr: i.opcode = Op::Orrs; break;
            case Op::Eor: i.opcode = Op::Eors; break;
            case Op::Mov: i.opcode = Op::Movs; break;
            default: continue;
            }
            i.defs.push_back(hard(apsr));
            code.erase(code.end() - 2);
            changed = true;
            break;
        }
    }
    native::discard_debug_values(f, shifted);
    if (folded_boolean) (void)native::eliminate_dead_definitions(f, {}, true);
    return changed || folded_boolean;
}

void optimize(native::FunctionLowering& lowering) {
    const auto& options = lowering.options;
    native::MachineFunctionPassManager manager;
    const Encoding state(lowering.subtarget);
    const bool compact = state.thumb &&
        (options.optimize_for == OptimizationGoal::Size || options.optimize_for == OptimizationGoal::MinimumSize);
    // A naked function has few registers at any level: see its offsets below.
    manager.add(passes[0], [&](auto& f) {
        return (options.cprop_registers || lowering.entity.naked) && native::propagate_word_copies(f, Op::Phi);
    });
    manager.add(passes[1], [&](auto& f) {
        return options.machine_cse && native::eliminate_redundant_expressions(f, [](const auto& i) {
            const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
            return i.kind == InstructionKind::Target && !phi(i) && !i.has_side_effects && !i.may_load &&
                   !i.may_store && i.defs.size() == 1 && virt(i.defs.front()) && i.clobbers.empty() &&
                   std::ranges::all_of(i.uses, virt);
        });
    });
    manager.add(passes[2], [&](auto& f) {
        return options.machine_combine && options.register_allocation && !lowering.entity.naked &&
               combine_products(f, lowering.subtarget, options.optimize_for);
    });
    manager.add(passes[3], [&](auto& f) {
        bool changed = (options.combine_addresses || lowering.entity.naked) &&
                       fold_offsets(f, !state.t16 && options.peephole2 && options.register_allocation &&
                                       !lowering.entity.naked, state);
        if (compact && options.machine_load_cse && !lowering.entity.naked)
            changed |= native::eliminate_redundant_loads(f, [](const auto& i) {
                return !i.is_volatile_access && i.clobbers.empty() &&
                       (i.opcode == Op::Ldr || i.opcode == Op::Ldrb || i.opcode == Op::Ldrh ||
                        i.opcode == Op::Ldrsb || i.opcode == Op::Ldrsh || i.opcode == Op::Vldr) &&
                       std::ranges::all_of(i.uses, [](auto r) { return r.kind == machine::RegisterKind::Virtual; });
            });
        return changed;
    });
    manager.add(passes[4], [&](auto& f) {
        if (!options.machine_combine || !options.register_allocation || lowering.entity.naked) return false;
        const bool speed = options.optimize_for == OptimizationGoal::Speed;
        bool changed = (speed || (compact && state.t16) || !lowering.subtarget.has_feature("v5t")) &&
                       fold_words(f, state, speed || compact);
        if (options.cprop_registers && (state.t16 || speed || compact) && redundant_extensions(f)) {
            (void)native::propagate_word_copies(f, Op::Phi);
            changed = true;
        }
        changed |= narrow_comparisons(f, state);
        const bool products = speed && state.vfp(lowering.subtarget) &&
                              options.floating_environment == floating::Environment{};
        if (products && options.cprop_registers && bypass_bank_moves(f)) {
            (void)native::propagate_word_copies(f, Op::Phi);
            changed = true;
        }
        if (!state.t16) changed |= fold_operands(f, lowering.subtarget, speed, products || compact);
        if (options.cprop_registers && lowering.subtarget.has_feature("neon") && folded_extensions(f)) {
            (void)native::propagate_word_copies(f, Op::Phi);
            changed = true;
        }
        return changed;
    });
    manager.add(passes[5], [&](auto& f) {
        return options.register_allocation && native::eliminate_dead_definitions(f, {}, true);
    });
    manager.add(passes[6], [&](auto& f) {
        if (!options.machine_combine || !options.register_allocation || lowering.entity.naked ||
            options.optimize_for != OptimizationGoal::Speed || state.t16 ||
            (!state.thumb && !lowering.subtarget.has_feature("v6")) || !saturate(f)) return false;
        (void)native::eliminate_dead_definitions(f, {}, true);
        return true;
    });
    manager.add(passes[7], [&](auto& f) {
        if (!options.jump_tables || lowering.entity.naked) return false;
        native::JumpTablePolicy policy;
        policy.goal = options.optimize_for;
        policy.costs = costs(lowering.subtarget, options.optimize_for);
        policy.equality_branch = equality_branch;
        if (!state.thumb && policy.goal == OptimizationGoal::Speed) {
            policy.max_padded_entries_per_case = 2;
            policy.selector_maximum = [](const auto& block, auto key) -> std::optional<std::uint64_t> {
                for (const auto& i : block.instructions) {
                    if (i.defs.size() != 1 || i.defs.front() != key) continue;
                    if (i.opcode == Op::Uxtb || i.opcode == Op::Ldrb) return 255;
                    if (i.opcode == Op::And && i.uses.size() == 1 && i.operands.size() == 2)
                        if (const auto* mask = std::get_if<machine::ImmediateOperand>(&i.operands[1]))
                            return mask->value;
                }
                return {};
            };
        }
        policy.is_phi = phi;
        policy.is_addressable = [&](auto id) {
            return std::ranges::any_of(f.labels, [&](const auto& label) { return label.block == id; });
        };
        if (!native::form_jump_tables(f, policy)) return false;
        const auto count = f.blocks.size();
        for (std::size_t n = 0; n < count; ++n) {
            auto& block = f.blocks[n];
            if (block.instructions.empty()) continue;
            if (auto index = native::jump_table_index(block.instructions.back()))
                dispatch(f, lowering.module, block, *index, state, options.optimize_for, options.position_independent);
        }
        return true;
    });
    manager.add(passes[8], [&](auto& f) {
        if (!options.machine_combine || !options.compare_branch_fusion || lowering.entity.naked) return false;
        const bool branches = branch_flags(f, state, compact && !state.t16);
        const bool carries = carry_flags(f, state);
        return (!state.t16 && value_flags(f, state, compact)) || carries || branches;
    });
    manager.add(passes[9], [&](auto& f) {
        if (!options.move_loop_invariants || !options.register_allocation || lowering.entity.naked ||
            options.optimize_for != OptimizationGoal::Speed ||
            (state.t16 && lowering.subtarget.has_feature("v5t"))) return false;
        // One instruction forms a small constant. Keep it on paths that most
        // passes do not take, such as the arms of a dispatch.
        const auto small = [](const auto& i) {
            return i.opcode == Op::Mov && i.uses.empty() && i.defs.size() == 1 && !i.patch;
        };
        std::vector<bool> steady(state.t16 ? 0 : f.virtual_registers.size());
        if (!steady.empty()) {
            const auto headers = native::innermost_loop_headers(f);
            const auto runs = native::estimated_block_frequencies(f, 1024);
            for (const auto& block : f.blocks) {
                const auto b = block.id.value;
                if (!headers[b] || 2 * runs[b] < runs[*headers[b]]) continue;
                for (const auto& i : block.instructions)
                    if (small(i) && i.defs[0].kind == machine::RegisterKind::Virtual) steady[i.defs[0].id] = true;
            }
        }
        native::LoopConstantPolicy policy;
        policy.is_constant = [&](const auto& i) {
            return i.opcode == Op::Literal || i.opcode == Op::Vliteral ||
                   (!state.t16 && small(i) && i.defs[0].kind == machine::RegisterKind::Virtual && steady[i.defs[0].id]);
        };
        policy.is_phi = phi;
        policy.bank = [&](machine::Register r) -> std::optional<unsigned> {
            if (r.kind != machine::RegisterKind::Virtual) return {};
            return f.virtual_register_classes[r.id] == machine::VirtualRegisterClass::Floating ? 1U : 0U;
        };
        const auto count = [&](std::size_t bank) {
            return bank < lowering.file.classes.size()
                ? static_cast<unsigned>(std::ranges::count_if(lowering.file.classes[bank].order,
                      [&](auto r) { return lowering.file.available(r); })) : 0U;
        };
        // Class 2 holds the doubles. Leave room for PHIs and their copies.
        policy.colors = {count(0), count(state.t16 ? 9 : 2)};
        const unsigned room = state.t16 ? 0 : 3;
        for (const auto n : policy.colors) policy.capacity.push_back(n > room ? n - room : 0);
        if (policy.colors.front() <= 2) return false;
        policy.prioritize_latch = policy.price_backedges = !state.t16;
        return native::hoist_loop_constants(f, policy);
    });
    (void)manager.run(lowering.selected.function, lowering.printer, lowering.diagnostics, phi);
}

native::InstructionConstraints constraints(const machine::Instruction& i) {
    native::InstructionConstraints result;
    if (i.opcode == Op::WordCopy)
        for (auto base : i.uses) result.distinct.emplace_back(i.defs.front(), base);
    // Before ARMv6, Rm must differ from the destination(s) of a multiply.
    if (i.opcode == Op::Mul || i.opcode == Op::Mla || i.opcode == Op::Smull ||
        i.opcode == Op::Umull || i.opcode == Op::LongProduct)
        for (auto d : i.defs) result.distinct.emplace_back(d, i.uses.front());
    if (i.opcode == Op::Atomic || i.opcode == Op::AtomicPair)
        for (auto d : i.defs) {
            for (auto u : i.uses) result.distinct.emplace_back(d, u);
            // The exclusive loop writes its status into IP before
            // the result registers have had their last use.
            result.distinct.emplace_back(d, hard(ip));
        }
    // Narrowing consumes the second Q after defining the low D.
    if (opcode(i.opcode) >= Op::Nxtn && opcode(i.opcode) <= Op::NroundNarrow && i.uses.size() == 2)
        result.distinct.emplace_back(i.defs[0], i.uses[1]);
    // The preparatory copy into Rd must preserve the field source.
    if (i.opcode == Op::Bfi) result.distinct.emplace_back(i.defs[0], i.uses[1]);
    if (i.opcode == Op::Divide)
        for (auto d : i.defs) result.distinct.emplace_back(d, i.uses[1]);
    // A short commutative operation may consume either input. The final
    // word selector puts the one sharing the result in the tied position.
    if (!i.ties.empty() && thumb_commutes(opcode(i.opcode))) return result;
    for (auto tie : i.ties)
        for (unsigned n = 0; n < i.uses.size(); ++n)
            if (n != tie.use) result.distinct.emplace_back(i.defs[tie.definition], i.uses[n]);
    return result;
}

// Parallel copies without SIMD lane transfers can only use doubles
// with addressable S aliases. Apply this to the scratch search too.
void reserve_phi_units(const machine::Function& f, native::RegisterFile& file, const Subtarget& cpu) {
    if (!cpu.has_feature("vfpv3") || cpu.has_feature("neon")) return;
    for (const auto& block : f.blocks) for (const auto& i : block.instructions) {
        if (phi(i) && f.virtual_register_classes[i.defs.front().id] == machine::VirtualRegisterClass::Floating) {
            for (unsigned id = 48; id < apsr; ++id) file.reserved.insert(id);
            return;
        }
    }
}

// Spills can push a slot beyond the immediate range of its access.
// Check the finished layout, including copies introduced by spilling.
bool frame_needs_scratch(const machine::Function& f, const Subtarget& cpu) {
    const Encoding encoding(cpu);
    if (f.frame.program->target_stack_effects) return true;
    for (const auto& slot : f.stack_slots)
        if (!slot.elided && slot.name == "$phi.cycle" && *slot.frame_offset > 1020) return true;
    for (const auto& block : f.blocks) for (const auto& i : block.instructions) {
        if (i.opcode == Op::StackAddress) continue;
        // Even a transfer between low registers can break a cycle
        // using a high D lane. The lane moves go through IP.
        if (cpu.has_feature("neon") && phi(i) &&
            f.virtual_register_classes[i.defs.front().id] == machine::VirtualRegisterClass::Floating) return true;
        for (const auto& operand : i.operands) {
            const auto* at = std::get_if<machine::StackSlotOperand>(&operand);
            if (!at) continue;
            const auto offset = static_cast<std::int64_t>(*f.stack_slots[at->slot.value].frame_offset) + at->offset;
            auto op = opcode(i.opcode);
            if (i.kind == InstructionKind::Copy) {
                const auto data = i.defs.empty() ? i.uses.front() : i.defs.front();
                const bool vfp = data.kind == machine::RegisterKind::Virtual
                    ? f.virtual_register_classes[data.id] == machine::VirtualRegisterClass::Floating : floating(data.id);
                if (data.mode.bits == 128 && offset) return true;
                op = vfp ? Op::Vldr : access(true, (data.mode.bits + 7U) / 8);
            }
            if (!encoding.sp_offset(op, offset)) return true;
        }
    }
    return false;
}

// In a short Thumb function the low scratch is only needed on the
// outside of the body (between the low and high frame transfers).
// Bound the branch walk including unshared literals, both exits of
// a conditional, copies on PHI edges and the full return epilogue.
bool thumb_body_needs_scratch(const machine::Function& f, bool selected, bool saved_link = false) {
    if (!saved_link && !f.jump_tables.empty()) return true;
    using K = machine::InstructionKind;
    unsigned bytes = 0;
    for (const auto& b : f.blocks) for (const auto& i : b.instructions) {
        if ((!saved_link && (i.kind == K::Call || i.kind == K::IndirectBranch)) || i.local_program ||
            i.opcode == Op::Builtin || i.opcode == Op::WordCopy || i.opcode == Op::Divide ||
            i.opcode == Op::Atomic || i.opcode == Op::AtomicPair || i.opcode == Op::Allocate ||
            (i.kind == K::Return && !i.operands.empty())) return true;
        // On the first visit count only what survives allocation.
        // Copies can coalesce and constants can be rematerialized.
        if (selected && (i.kind == K::Copy || i.opcode == Op::Literal || i.opcode == Op::Mov)) continue;
        // A parallel copy can split its edge, use a spill slot or
        // break a cycle with three instructions. A literal can own
        // a separate pool with a jump and alignment padding.
        if (phi(i)) bytes += 12 * static_cast<unsigned>(i.operands.size());
        else if (i.kind == K::Return)
            bytes += selected ? 4 : 4 + 18 * static_cast<unsigned>(f.frame.program->epilogue.size());
        else if (i.kind == K::ConditionalBranch || i.opcode == Op::Boolean || i.opcode == Op::Select ||
                 i.opcode == Op::LongProduct || i.opcode == Op::Smull || i.opcode == Op::Umull ||
                 i.opcode == Op::StackAddress || i.opcode == Op::CmpEq) bytes += 32;
        else if (i.opcode == Op::Literal) bytes += 20;
        else if (i.kind == K::Call) bytes += 8;
        else if (i.kind == K::Branch) bytes += 12;
        else bytes += 6;
        // With LR saved a BL can reach four MiB in either direction.
        if (bytes > (saved_link ? 4000000U : 2000U)) return true;
    }
    return false;
}

bool thumb_needs_scratch(const machine::Function& f, const Subtarget& cpu, const CompilerOptions& options) {
    if (frame_needs_scratch(f, cpu)) return true;
    for (const auto& slot : f.stack_slots)
        if (!slot.elided && slot.spill_for && (slot.size != 4 || *slot.frame_offset > 1020)) return true;
    return thumb_body_needs_scratch(f, false, thumb_link_branches(f, cpu, options));
}

// An interpreter whose handlers call.
bool calling_dispatch(const machine::Function& f) {
    if (f.jump_tables.empty()) return false;
    native::DenseSet handlers(f.blocks.size());
    for (const auto& table : f.jump_tables)
        for (auto id : table.entries) handlers.insert(id.value);
    const auto calls = [&](const machine::Block& block) {
        return handlers.contains(block.id.value) && std::ranges::any_of(block.instructions, [](const auto& i) {
            return i.kind == InstructionKind::Call && !i.must_tail && !i.tail_transfer;
        });
    };
    if (std::ranges::none_of(f.blocks, calls)) return false;
    const auto runs = native::estimated_block_frequencies(f, 1024);
    std::optional<std::size_t> hottest;
    for (const auto& block : f.blocks)
        if (!block.instructions.empty() && block.instructions.back().kind == InstructionKind::IndirectBranch &&
            (!hottest || runs[block.id.value] > runs[*hottest])) hottest = block.id.value;
    return hottest && native::outruns_inner_loops(native::loop_depths(f), runs, *hottest);
}

// Count extra halfwords over BX LR. A POP into PC includes the return.
unsigned return_cost(const machine::Function& f) {
    if (!f.frame.program) return 0;
    const auto& leave = f.frame.program->epilogue;
    unsigned extra = 0;
    for (const auto& i : leave) {
        const auto& effect = *i.frame_effect;
        const bool wide = std::ranges::any_of(effect.transfers, [](const auto& t) {
            return t.reg.id >= 8 && t.reg.id != lr;
        });
        // Thumb-1 pops high registers into low ones and moves each.
        const bool passed = !effect.transfers.empty() && effect.transfers.front().reg.id >= 8 && !i.clobbers.empty();
        extra += passed ? 1U + static_cast<unsigned>(effect.transfers.size()) : wide ? 2U : 1U;
    }
    if (!leave.empty() && !leave.back().frame_effect->transfers.empty() &&
        leave.back().frame_effect->transfers.back().reg.id == lr) --extra;
    return extra;
}

void share_tails(machine::Function& f, bool thumb) {
    native::CrossjumpPolicy policy;
    policy.is_phi = phi;
    policy.condition_is_pure = [](const auto&) { return false; };
    const bool final = thumb && f.frame.components.empty() && !f.frame.regional();
    bool sibling = false;
    if (final) machine::for_each_instruction(f, [&](const auto& i) { sibling |= i.must_tail || i.tail_transfer; });
    policy.eligible = [final, sibling](const auto& i) {
        if (i.kind == InstructionKind::Scratch || i.kind == InstructionKind::ConditionalBranch ||
            i.opcode == Op::Builtin) return false;
        if (!final) return i.kind != InstructionKind::Call;
        // Keep carry and predicate dependencies in one block. A
        // sibling call consumes the return that follows it.
        return !i.must_tail && !i.tail_transfer && !(sibling && i.kind == InstructionKind::Return) &&
               std::ranges::find(i.uses, hard(apsr)) == i.uses.end();
    };
    if (final) {
        // A short B costs one halfword. Share even a stack adjustment
        // and a POP when their combined width pays for the new jump.
        policy.instruction_cost = [](const auto& i) {
            if (i.kind == InstructionKind::Branch) return 0U;
            if (i.kind == InstructionKind::Call) return 2U;
            return i.opcode == Op::WordCopy ? 3U : 1U;
        };
        (void)native::crossjump_final_tails(f, std::move(policy), machine::framed_blocks(f), return_cost(f));
        return;
    }
    // A short shared tail can add a taken branch to each iteration of
    // a dispatch loop or break predication. Require repeated groups of
    // frame transfers or a complete record copy in this case.
    policy.jump_cost = 2;
    policy.instruction_cost = [](const auto& i) {
        if (i.opcode == Op::WordCopy) return 3U;
        return i.spill_value ? 1U : 0U;
    };
    policy.shares = [&](auto id) {
        unsigned cost = 0;
        for (const auto& i : f.blocks[id.value].instructions)
            if ((cost += policy.instruction_cost(i)) > policy.jump_cost) return true;
        return false;
    };
    (void)native::crossjump_allocated_tails(f, policy);
}

class Backend final : public native::FunctionBackend {
public:
    Backend() : FunctionBackend(facts()) {}
    std::string_view architecture() const override { return "arm"; }
    native::MachineNames machine_names() const override {
        return {mnemonic, [](machine::PhysicalRegisterId id, machine::IntegerMode mode) {
            return name(hard(id.value, mode.bits));
        }};
    }
    native::JumpTableCosts dispatch_costs(const Subtarget& cpu, const CompilerOptions& options, unsigned) const override {
        return costs(cpu, options.optimize_for);
    }
    static std::string fpu(const Subtarget& cpu) {
        if (Encoding(cpu).vfp(cpu))
            for (auto f : {"fpv5-d16", "fpv5-sp-d16", "fpv4-sp-d16", "neon-vfpv4", "neon-fp16",
                           "neon", "vfpv3", "vfpv3-d16", "vfpv2"})
                if (cpu.has_feature(f)) return std::string(".fpu ") + f + "\n";
        return ".fpu softvfp\n";
    }
    void function_directives(std::string& text, const Subtarget& cpu) const override {
        const auto arch = [](const Subtarget& target) {
            for (auto name : {"v7e-m", "v7-m", "v6-m", "v7-a", "v6t2", "v6k", "v6", "v5te", "v5t"})
                if (target.has_feature(name)) return std::string(".arch arm") + name + "\n";
            return std::string(".arch armv4t\n");
        };
        const auto change = [&](const Subtarget& from, const Subtarget& to) {
            std::string directives;
            const bool reset = arch(from) != arch(to);
            if (reset) directives += arch(to);
            for (auto extension : {"idiv", "mp", "sec", "virt"}) {
                if (to.has_feature("v7-m") || (!reset && from.has_feature(extension) == to.has_feature(extension)))
                    continue;
                if (to.has_feature(extension)) directives += std::string(".arch_extension ") + extension + "\n";
                else if (!reset) directives += std::string(".arch_extension no") + extension + "\n";
            }
            if (reset || fpu(from) != fpu(to)) directives += fpu(to);
            return directives;
        };
        text.insert(0, change(cpu.translation(), cpu));
        text += change(cpu, cpu.translation());
        // The emitter chooses the entry state, which can differ from
        // the body. Always restore the translation's state on exit.
        if (Encoding(cpu).thumb != Encoding(cpu.translation()).thumb)
            text += Encoding(cpu.translation()).thumb ? ".thumb\n" : ".arm\n";
    }
    void format_directives(std::string& text, const Subtarget& cpu) const override {
        // GNU ARM uses @ for comments and % for ELF directive arguments.
        for (std::size_t start = 0; start < text.size();) {
            const auto end = text.find('\n', start);
            const auto line = std::string_view(text).substr(start, end - start);
            const auto first = line.find_first_not_of(" \t");
            if (first != line.npos && (line.substr(first).starts_with(".section ") ||
                                       line.substr(first).starts_with(".pushsection ") ||
                                       line.substr(first).starts_with(".type "))) {
                const auto at = line.find(",@");
                if (at != line.npos) text[start + at + 1] = '%';
            }
            if (end == text.npos) break;
            start = end + 1;
        }
        std::string prefix = ".syntax unified\n";
        prefix += Encoding(cpu).thumb ? ".thumb\n" : ".arm\n";
        if (cpu.has_feature("idiv") && !cpu.has_feature("v7-m")) prefix += ".arch_extension idiv\n";
        if (Encoding(cpu).vfp(cpu)) prefix += fpu(cpu);
        if (cpu.has_feature("v6-m")) prefix += ".eabi_attribute 24,1\n.eabi_attribute 25,1\n.eabi_attribute 23,3\n";
        if (floating_arguments(cpu.abi_info())) prefix += ".eabi_attribute 28,1\n";
        text.insert(0, prefix);
    }
    bool validate_hir(const hir::Module& module, const Subtarget& cpu, const CompilerOptions&,
                      Diagnostics& diagnostics) const override {
        if (cpu.object_format() != ObjectFormat::Elf) diagnostics.command_error("ARM code generation requires ELF");
        if (Encoding(cpu).thumb && !Encoding(cpu).t16 && !Encoding::v7(cpu))
            diagnostics.command_error("-mthumb code generation requires ARMv7-A");
        for (const auto& object : module.objects)
            if (object.is_thread_local && (!cpu.has_feature("v6k") ||
                (Encoding(cpu).t16 && !cpu.has_feature("a32"))))
                diagnostics.error(object.location, "ARM thread pointer requires ARMv6K or later with MRC");
        if (!Encoding(cpu).vfp(cpu)) {
            if (floating_arguments(cpu.abi_info()))
                diagnostics.command_error("ARM floating argument registers require VFP");
            else for (const auto& entity : module.functions) {
                const auto* abi = native::interfaces::abi_model(entity.abi, cpu.target());
                if (abi && floating_arguments(*abi))
                    diagnostics.error(entity.location, "ARM floating argument registers require VFP");
            }
        }
        for (const auto& f : module.functions) {
            if (!f.target_override) continue;
            const auto& local = *f.target_override;
            if (Encoding(local).thumb && !Encoding(local).t16 && !Encoding::v7(local))
                diagnostics.error(f.location, "target thumb code generation requires ARMv7-A");
        }
        validate_interfaces(module, cpu, diagnostics);
        return !diagnostics.errors();
    }

private:
    std::optional<native::SelectedFunction> select_function(const mir::ManagedFunction& f, const hir::Module& module,
        const Subtarget& cpu, const CompilerOptions& options, Diagnostics& diagnostics) const override {
        return arm::select(f, module, cpu, options, diagnostics);
    }
    native::RegisterFile register_file(const Subtarget& cpu, const CompilerOptions& opts, const AbiEntry& abi) const override {
        return arm::register_file(cpu, opts, abi);
    }
    std::span<const native::MachinePassInfo> selected_passes() const override { return passes; }
    std::optional<unsigned> lower_function(native::FunctionLowering& lowering) const override {
        auto& f = lowering.selected.function;
        const auto& options = lowering.options;
        const Encoding state(lowering.subtarget);
        optimize(lowering);
        // Several extensions in one block can make the narrow inputs
        // compete with their word copies at the same join. For isolated
        // copies leave the allocator free to split the live range.
        const bool merge = options.cprop_registers && options.register_allocation && !state.t16 &&
            options.optimize_for == OptimizationGoal::Speed && !lowering.entity.naked &&
            std::ranges::any_of(f.blocks, [](const auto& block) {
                unsigned count = 0;
                for (const auto& i : block.instructions)
                    if (native::plain_copy(i) && i.uses[0].mode.bits < 32 &&
                        i.defs[0].mode.bits == 32 && ++count == 2) return true;
                return false;
            });
        native::widen_integer_registers(f);
        if (merge) (void)native::propagate_word_copies(f, Op::Phi);
        native::AllocationPolicy policy;
        policy.enabled = options.register_allocation || lowering.entity.naked;
        policy.track_fixed_operands = policy.read_bound_registers = lowering.entity.naked;
        policy.coalesce_colored_copies = options.register_allocation;
        policy.leave_wanted_registers = options.register_allocation;
        policy.is_phi = phi;
        policy.constraints = constraints;
        if (options.rematerialize) policy.is_rematerializable = [](const auto& i) {
            return i.opcode == Op::Literal || (i.opcode == Op::Mov && i.uses.empty());
        };
        const bool speed = options.optimize_for == OptimizationGoal::Speed;
        const bool size = options.optimize_for == OptimizationGoal::Size ||
                          options.optimize_for == OptimizationGoal::MinimumSize;
        // Even a high-register home needs a move for a low-only
        // operation. Charge the repeated cost on competing loop paths.
        const auto& schedule = lowering.subtarget.schedule();
        policy.price_loop_spills = speed && options.register_allocation && !lowering.entity.naked &&
            (state.t16 || (!schedule.empty() && schedule[1] > schedule[0]));
        // The bodies of software operations run on every call, whatever a cold
        // path of theirs would like to keep.
        const bool arithmetic = speed && options.register_allocation && !state.t16 &&
            mir::shared_operation(lowering.entity) && lowering.entity.parameters.size() == 2 &&
            hir::is_floating(lowering.module, lowering.entity.result_type) &&
            hir::type_bits(lowering.module, lowering.entity.result_type) <= 64;
        policy.fewer_saves = size;
        if (options.register_allocation && !lowering.entity.naked)
            policy.exchange = size ? native::AllocationPolicy::Exchange::Size : native::AllocationPolicy::Exchange::Speed;
        policy.schedule_reloads = policy.price_loop_spills && !state.t16 && options.schedule_insns2;
        policy.split_reload_regions = policy.price_loop_spills && !state.t16;
        if (speed && options.register_allocation && !lowering.entity.naked) policy.lending_phi = Op::Phi;
        policy.loop_constants = options.move_loop_invariants;
        // With only eight low registers, overlapping groups of
        // reloads rarely fit together. Try one independent set
        // except in the shared software routines.
        if (state.t16 && speed && !mir::shared_operation(lowering.entity)) policy.reload_trials = 1;
        policy.keep_region_reloads = speed ||
            (size && options.peephole2 && options.register_allocation && !lowering.entity.naked);
        // The state shared by the arms of a switch can stay live across
        // hundreds of instructions while being read on every iteration.
        policy.prioritize_spill_cost = arithmetic ||
            (options.register_allocation && !lowering.entity.naked && calling_dispatch(f));
        // A writeback can replace the increment only when its input
        // and result share a register. Keep this a preference so a
        // still-live old cursor needs no compensating copy.
        if (options.peephole2 && options.register_allocation) {
            std::vector<bool> bases(f.virtual_registers.size());
            for (const auto& block : f.blocks) for (const auto& i : block.instructions) {
                const auto op = opcode(i.opcode);
                if (op < Op::Ldr || op > Op::Strh || i.uses.size() != 1U + i.may_store ||
                    i.is_volatile_access || i.uses.back().kind != machine::RegisterKind::Virtual) continue;
                bases[i.uses.back().id] = true;
            }
            policy.preferred_uses = [bases = std::move(bases)](const auto& i) -> std::vector<std::size_t> {
                if ((i.opcode == Op::Add || i.opcode == Op::Sub) && i.uses.size() == 1 &&
                    i.uses[0].kind == machine::RegisterKind::Virtual && i.uses[0].id < bases.size() &&
                    bases[i.uses[0].id]) return {0};
                return {};
            };
            if (state.thumb && !state.t16 && !lowering.entity.naked)
                prefer_narrow(policy, f, options.optimize_for);
        }
        policy.call_split = [speed](const native::CallSplitCosts& c) {
            return speed ? c.use_weight + c.hottest_use >= 2 * c.call_weight : c.uses + 1 >= 2 * c.calls;
        };
        native::hold_states(f);
        if (state.t16 && options.schedule_insns && options.register_allocation && !lowering.entity.naked)
            schedule_thumb1(f, lowering.file, speed);
        if (!state.t16 && speed && options.schedule_insns && options.register_allocation && !lowering.entity.naked)
            schedule_values(f, lowering.subtarget, lowering.file, lowering.own);
        if (state.t16) constrain_thumb1(f, policy);
        else policy.destructive = [ties = speed || lowering.subtarget.has_feature("neon")](const auto& i) {
            if (i.opcode == Op::Bfi) return std::vector<machine::OperandTie>{{0, 0}};
            return ties ? std::vector<machine::OperandTie>(i.ties.begin(), i.ties.end())
                        : std::vector<machine::OperandTie>{};
        };
        auto& file = lowering.file;
        if (f.frame.dynamic_stack || f.frame.cfa_anchor_register) file.reserved.insert(fp);
        reserve_phi_units(f, file, lowering.subtarget);
        auto own = lowering.own;
        bool link = false, tail = false, read_link = false;
        for (auto& block : f.blocks) for (auto& i : block.instructions) {
            if (i.kind == InstructionKind::Call) {
                if (i.must_tail || i.tail_transfer) tail = true;
                else {
                    link = true;
                    // ARMv4T sets LR from PC before BX reads the target.
                    if (!lowering.subtarget.has_feature("v5te") &&
                        std::holds_alternative<machine::RegisterOperand>(i.operands.front())) {
                        using C = machine::OperandConstraint;
                        i.constraints.push_back({C::Role::Use, 0, C::Kind::Subset, 0, {}});
                    }
                }
            }
            if (std::ranges::find(i.uses, hard(lr)) != i.uses.end()) read_link = true;
        }
        if (state.t16 && !lowering.entity.naked && !f.frame.dynamic_stack && !link && !tail &&
            !register_reserved(lowering.subtarget.target(), options, lowering.abi, "r12")) {
            // Only a leaf can keep a spill in IP. On older cores a
            // flag-preserving low move also needs a high temporary.
            bool bridge = false;
            if (!state.low_move) machine::for_each_instruction(f, [&](const auto& i) {
                bridge |= std::ranges::find(i.uses, hard(apsr)) != i.uses.end();
            });
            if (!bridge) file.reserved.erase(ip);
        }
        if (lowering.entity.naked) file.reserved.insert(ip);
        else if (!state.t16 && options.register_allocation && !read_link && (link || !tail) &&
                 lowering.abi.interrupt_return == InterruptReturn::Ordinary &&
                 !register_reserved(lowering.subtarget.target(), options, lowering.abi, "r14")) {
            file.reserved.erase(lr);
            // A leaf must pay for saving the link if it uses this color.
            if (!link && !lowering.abi.no_caller) own.preserved_bits[lr] = 32;
        }
        const auto temp = state.t16 ? thumb_scratch(lowering.subtarget, options) : ip;
        if (state.t16 && (speed || size) && options.register_allocation && !lowering.entity.naked &&
            own.preserved_bits[temp] >= 32 && !options.position_independent && (!link || size) && !tail &&
            !f.frame.dynamic_stack && !f.frame.cfa_anchor_register &&
            !register_reserved(lowering.subtarget.target(), options, lowering.abi, name(hard(temp))) &&
            (!speed || !thumb_body_needs_scratch(f, true)))
            file.reserved.erase(temp);
        native::place_implicit_defs(f, phi);
        // Keep a copy for a frame retry only when the allocator
        // can use the scratch register in the first place.
        std::optional<native::SelectedFunction> original;
        if (!file.reserved.contains(temp)) original.emplace(lowering.selected);
        for (;;) {
            if (!native::allocate_registers(f, file, own, policy, lowering.diagnostics).valid) return {};
            reserve_exchange_slot(f, file, own);
            if (state.t16 && options.register_allocation && !lowering.entity.naked)
                thumb_homes(f, file, options.optimize_for, options.move_loop_invariants,
                            thumb_scratch(lowering.subtarget, options), !lowering.subtarget.has_feature("a32"));
            lowering.printer.print(native::MachinePoint::Allocation, f);
            if (!arm::frame(lowering)) return {};
            if (file.reserved.contains(temp)) break;
            const bool needed = state.t16 ? thumb_needs_scratch(f, lowering.subtarget, options) :
                                            frame_needs_scratch(f, lowering.subtarget);
            if (!needed) break;
            file.reserved.insert(temp);
            lowering.selected = std::move(*original);
        }
        if (state.thumb && size && options.register_allocation && !lowering.entity.naked) {
            if (!state.t16 && f.frame.program && options.combine_addresses && options.fold_frame_offsets)
                native::fold_frame_offsets(f, Op::StackAddress, Op::Add, Op::Sub, phi,
                    [&](const machine::StackSlot& slot, std::int32_t, std::int32_t offset) {
                        const auto n = static_cast<std::int64_t>(*slot.frame_offset) + offset;
                        return state.immediate(Op::Add, static_cast<unsigned>(std::abs(n)));
                    });
            if (options.machine_cse && !options.position_independent && !f.calls_returns_twice)
                (void)native::reuse_held_constants(f, {
                    [](const auto& i) { return i.opcode == Op::Literal || i.opcode == Op::Mov ||
                                                i.opcode == Op::Mvn || i.opcode == Op::StackAddress; },
                    phi,
                    [&](machine::Register r, const auto& visit) {
                        if (r.kind == machine::RegisterKind::Virtual) {
                            const auto unit = machine::storage_register(f, r.id);
                            if (!unit) return;
                            r.id = unit->value;
                        }
                        if (r.id < sp || r.id == lr) visit(r.id);
                    }});
        }
        return 32;
    }
    bool finalize_machine(machine::Module& module, const hir::Module& hir, const Subtarget& base,
                          const CompilerOptions& options, Diagnostics& diagnostics) const override {
        if (!machine::verify(module, diagnostics)) return false;
        for (auto& f : module.functions) {
            const auto& cpu = hir.function(f.source).processor(base);
            const auto& abi = *native::interfaces::abi_model(f.abi, cpu.target());
            auto file = register_file(cpu, options, abi);
            if (Encoding(cpu).t16) {
                file.copy_only = native::DenseSet(file.units.size());
                for (unsigned id = 8; id < sp; ++id) file.copy_only.insert(id);
                const auto temp = thumb_scratch(cpu, options);
                if (std::ranges::find(f.virtual_register_assignments, machine::PhysicalRegisterId{temp}) !=
                    f.virtual_register_assignments.end()) file.reserved.erase(temp);
                if (std::ranges::find(f.virtual_register_homes, machine::PhysicalRegisterId{ip}) != f.virtual_register_homes.end())
                    file.reserved.erase(ip);
            } else if (hir.function(f.source).naked || frame_needs_scratch(f, cpu)) file.reserved.insert(ip);
            if ((abi.no_caller || std::ranges::any_of(f.callee_saved_registers, [](auto r) { return r.value == lr; })) &&
                !register_reserved(cpu.target(), options, abi, "r14")) file.reserved.erase(lr);
            reserve_phi_units(f, file, cpu);
            // A copy cycle without a frame slot can borrow a single lane
            // of a high D register through IP. These lanes are legal for
            // copies only, never for allocating scalar VFP instructions.
            if (file.part_bits && cpu.has_feature("neon") &&
                std::ranges::none_of(f.stack_slots, [](const auto& slot) { return slot.name == "$phi.cycle"; })) {
                native::RegisterClass lanes;
                for (std::uint16_t id = 16; id < apsr; ++id) lanes.order.push_back({id});
                file.classes.push_back(std::move(lanes));
            }
            std::vector<machine::Register> scratch;
            if (Encoding(cpu).t16 && !f.virtual_register_homes.empty()) {
                scratch.resize(f.blocks.size());
                for (const auto& block : f.blocks) for (const auto& i : block.instructions)
                    if (i.kind == InstructionKind::Scratch)
                        scratch[block.id.value] = hard(f.virtual_register_assignments[i.defs[0].id]->value);
            }
            if (!finish_allocation(f, file, hir.function(f.source), abi, hir, cpu, options, diagnostics, fp,
                                   Op::Eor, constraints)) return false;
            if (!scratch.empty()) thumb_transfers(f, scratch);
            if (options.register_allocation && options.reorder_blocks) {
                (void)native::thread_jumps(f);
                const native::DispatchPaths dispatches(f, native::dispatch_budget(f, cpu, options));
                (void)native::schedule_block_layout(f, options.optimize_for, {.dispatches = &dispatches});
                constexpr native::BranchTests tests{[](const machine::Instruction& i) {
                    return i.opcode == Op::Cmp || i.opcode == Op::Tst || i.opcode == Op::Cmn || i.opcode == Op::Teq;
                }, [](machine::Instruction& i) { std::get<machine::ImmediateOperand>(i.operands[0]).value ^= 1; }};
                native::improve_fallthroughs(f, options.optimize_for == OptimizationGoal::Speed, tests);
            }
            native::settle_resolved_locations(f);
            native::physicalize_registers(f);
            const bool compact = options.register_allocation && !hir.function(f.source).naked &&
                (options.optimize_for == OptimizationGoal::Size || options.optimize_for == OptimizationGoal::MinimumSize);
            if (compact && options.cprop_registers) {
                const auto word = [](const auto& i) {
                    return native::plain_copy(i) && i.clobbers.empty() && i.defs[0].id < sp && i.uses[0].id < sp;
                };
                const auto barrier = [](const auto& i) {
                    return i.kind == InstructionKind::Call || i.opcode == Op::Builtin || i.opcode == Op::WordCopy;
                };
                native::elide_redundant_physical_copies(f, {sp, word, barrier});
            }
            if (compact && options.crossjumping)
                share_tails(f, Encoding(cpu).thumb);
            assign_copy_registers(f, file, hir, cpu, options, Op::WordCopy, 0, ip + 1);
            final_words(f, cpu, options, diagnostics, hir.function(f.source).naked);
        }
        return !diagnostics.errors();
    }
    bool verify_machine(const machine::Module& module, const Subtarget& cpu, const CompilerOptions&,
                        Diagnostics& diagnostics) const override {
        for (const auto& f : module.functions) {
            const Encoding encoding(f.target_override ? *f.target_override : cpu);
            if (!f.frame.finalized || !f.frame.program || f.frame.program->stack_pointer != hard(sp))
                diagnostics.error(f.location, "ARM frame must use r13");
            if (encoding.t16) verify_thumb1(f, diagnostics);
            else if (encoding.thumb) verify_thumb(f, diagnostics);
            for (const auto& block : f.blocks) for (const auto& i : block.instructions) {
                const auto op = opcode(i.opcode);
                if (op == Op::Rsc && !encoding.reverse_carry())
                    diagnostics.error(i.location, "reverse carry requires A32");
                if (!memory(op)) continue;
                const auto n = i.may_store ? 2U : 1U;
                const auto* offset = std::get_if<machine::ImmediateOperand>(&i.operands[n]);
                const auto last = std::get_if<machine::ImmediateOperand>(&i.operands.back());
                const auto value = last ? static_cast<std::int64_t>(last->value) : 0;
                const bool stack = std::get<machine::RegisterOperand>(i.operands[n - 1]).value.id == sp;
                const bool valid = !offset ? encoding.index(op, static_cast<unsigned>(value)) :
                                   n + 1 == i.operands.size() ? (stack ? encoding.sp_offset(op, value) : encoding.displacement(op, value)) :
                                   encoding.update(op, value);
                if (!valid) diagnostics.error(i.location, "invalid ARM addressing mode for the execution state");
            }
        }
        return !diagnostics.errors();
    }
    mir::ManagedAssembly emit_machine_assembly(machine::Module& module, const mir::ManagedModule&,
        const hir::Module& hir, const Subtarget& cpu, const CompilerOptions& options, Diagnostics& diagnostics) const override {
        return emit(module, hir, cpu, options, diagnostics, nullptr);
    }
    mir::ManagedAssembly emit_machine_assembly_with_debug(machine::Module& module, const mir::ManagedModule&,
        const hir::Module& hir, const Subtarget& cpu, const CompilerOptions& options,
        native::DebugInfo& debug, Diagnostics& diagnostics) const override {
        return emit(module, hir, cpu, options, diagnostics, &debug);
    }
};

} // namespace

const TargetBackend& backend() {
    static const Backend result;
    return result;
}

} // namespace cross::arm
