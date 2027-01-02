// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/passes.hpp"

#include "backend/native/control_flow.hpp"
#include "backend/native/flag_reuse.hpp"
#include "backend/native/jump_tables.hpp"
#include "backend/native/known_bits.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/variable_locations.hpp"
#include "backend/native/word_offsets.hpp"
#include "common/control_flow.hpp"
#include "target/powerpc/machine.hpp"

#include <algorithm>
#include <bit>
#include <ranges>

namespace cross::powerpc {

void insert_got_base(machine::Function& function, machine::Register base) {
    machine::Instruction setup;
    setup.location = function.location;
    setup.opcode = Opcode::GotBase;
    setup.defs = {base};
    setup.clobbers = {hard(link_register)};
    using C = machine::OperandConstraint;
    setup.constraints.push_back({C::Role::Def, 0, C::Kind::Subset, 1, {}});
    auto& code = function.blocks[function.entry.value].instructions;
    auto start = std::ranges::find_if(code, [](const auto& i) { return i.opcode != Opcode::Phi; });
    // A jump table can introduce the first GOT use after entry selection.
    // Capture the incoming LR before bcl replaces it with the local PC.
    for (auto it = start; it != code.end(); ++it)
        if (it->opcode == Opcode::Mflr) start = it + 1;
    code.insert(start, std::move(setup));
}

std::string table_label(const hir::Module& module, const machine::Function& function, std::size_t index) {
    return ".Lcross.ppc." + hir::label_stem(module.function(function.source)) + ".jump.table." + std::to_string(index);
}

namespace {

using machine::InstructionKind;
using native::block_operand;
using native::immediate_operand;
using native::register_operand;

unsigned imm(const machine::Instruction& i, unsigned index) {
    return static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands[index]).value);
}

struct Field {
    machine::Register source;
    unsigned rotation;
    std::uint32_t mask;

    // A circular run has one leading edge unless it covers the whole word.
    bool encodable() const {
        return mask == ~0U || std::has_single_bit(mask & ~std::rotr(mask, 1));
    }
    void write(machine::Instruction& i, std::optional<machine::Register> base = {}) const {
        const auto mb = mask == ~0U ? 0U : static_cast<unsigned>(std::countl_zero(mask & ~std::rotr(mask, 1)));
        const auto me = mask == ~0U ? 31U : static_cast<unsigned>(std::countl_zero(mask & ~std::rotl(mask, 1)));
        i.opcode = base ? Opcode::Rlwimi : Opcode::Rlwinm;
        i.uses = {source};
        i.operands = {register_operand(source), immediate_operand(rotation), immediate_operand(mb), immediate_operand(me)};
        if (base) {
            i.uses.push_back(*base);
            i.ties = {{0, 1}};
        }
    }
};

std::uint32_t rotate_mask(const machine::Instruction& i) {
    const auto mb = imm(i, 2), me = imm(i, 3);
    return std::rotr(~0U << ((mb - me - 1) & 31), static_cast<int>(mb));
}

using native::KnownBits;

KnownBits known_result(const machine::Instruction& i, const std::vector<KnownBits>& known) {
    const auto source = [&](unsigned n) {
        return i.uses[n].kind == machine::RegisterKind::Virtual ? known[i.uses[n].id] : KnownBits{};
    };
    const auto width = [](unsigned bits) { return KnownBits{bits, bits < 32 ? bits + 1 : 64}; };
    const auto masked = [&](std::uint32_t mask) { return width(static_cast<unsigned>(std::bit_width(mask))); };
    if (i.kind == InstructionKind::Copy && i.uses.size() == 1 && !i.may_load) return source(0);
    switch (decode_opcode(i.opcode)) {
    case Opcode::MovImmediate: return masked(imm(i, 0));
    case Opcode::Addi: {
        if (i.uses.size() != 1 || i.operands.size() != 2) return {};
        const auto bits = source(0).zero;
        if (bits >= 32 || !std::holds_alternative<machine::ImmediateOperand>(i.operands[1])) return {};
        const auto addend = imm(i, 1);
        const auto high = ((1U << bits) - 1) + addend;
        if (addend <= 0x7fffffffU) return masked(high);
        // An unsigned range shifted down can fit in a signed byte or halfword.
        return {32, 1U + static_cast<unsigned>(std::bit_width(std::max(~addend, high < addend ? high : 0U)))};
    }
    case Opcode::Lbz: return width(8);
    case Opcode::Lhz: case Opcode::Lhbrx: return width(16);
    case Opcode::Extsb: return {32, 8};
    case Opcode::Extsh: case Opcode::Lha: return {32, 16};
    case Opcode::Cntlzw: return width(6);
    case Opcode::Rlwinm: {
        const auto bits = std::min(source(0).zero, 32U);
        const auto input = bits == 32 ? ~0U : (1U << bits) - 1;
        return masked(std::rotl(input, static_cast<int>(imm(i, 1))) & rotate_mask(i));
    }
    case Opcode::Andi: return masked(imm(i, 1));
    case Opcode::Andis: return masked(imm(i, 1) << 16);
    case Opcode::And: return width(std::min(source(0).zero, source(1).zero));
    case Opcode::Or: case Opcode::Xor: return width(std::max(source(0).zero, source(1).zero));
    case Opcode::Ori: case Opcode::Xori: return width(std::max(source(0).zero, masked(imm(i, 1)).zero));
    case Opcode::Srawi: return {32, 32 - imm(i, 1)};
    // The carry as a mask, and the mask as 0 or 1.
    case Opcode::Subfe: return i.uses[0] == i.uses[1] ? KnownBits{32, 1} : KnownBits{};
    case Opcode::Neg: return source(0).sign == 1 ? width(1) : KnownBits{};
    default: return {};
    }
}

bool eliminate_redundant_extensions(machine::Function& f, unsigned step) {
    // subfe r, x - 1, x after addic of -1 is x != 0.
    std::vector<std::optional<machine::Register>> decremented(f.virtual_registers.size());
    for (const auto& block : f.blocks) for (const auto& i : block.instructions)
        if (i.opcode == Opcode::Addic && i.defs[0].kind == machine::RegisterKind::Virtual && imm(i, 1) == ~0U)
            decremented[i.defs[0].id] = i.uses[0];
    const auto known = native::known_bits(f, Opcode::Phi, [&](const auto& i, const auto& input) {
        if (i.opcode == Opcode::Subfe && i.uses[0].kind == machine::RegisterKind::Virtual &&
            decremented[i.uses[0].id] == i.uses[1]) return KnownBits{1, 2};
        return known_result(i, input);
    });
    bool changed = false;
    for (auto& block : f.blocks) for (auto& i : block.instructions) {
        if (step && (i.opcode == Opcode::Mullw || i.opcode == Opcode::Mulhw || i.opcode == Opcode::Mulhwu)) {
            // Only the right operand controls early termination.
            const auto groups = [&](machine::Register r) {
                const auto bits = r.kind == machine::RegisterKind::Virtual ? known[r.id] : KnownBits{};
                const auto width = i.opcode == Opcode::Mulhwu ? std::min(32U, bits.zero) : std::min(32U, bits.sign) - 1;
                return width / step;
            };
            if (groups(i.uses[0]) < groups(i.uses[1])) {
                std::swap(i.uses[0], i.uses[1]);
                std::swap(i.operands[0], i.operands[1]);
                changed = true;
            }
            continue;
        }
        if (i.uses.size() != 1 || i.uses[0].kind != machine::RegisterKind::Virtual ||
            i.defs.size() != 1 || i.defs[0].kind != machine::RegisterKind::Virtual) continue;
        const auto from = known[i.uses[0].id];
        switch (decode_opcode(i.opcode)) {
        case Opcode::Extsb: if (from.sign > 8) continue; break;
        case Opcode::Extsh: if (from.sign > 16) continue; break;
        case Opcode::Rlwinm:
            if (imm(i, 1) || from.zero > static_cast<unsigned>(std::countr_one(rotate_mask(i)))) continue;
            break;
        default: continue;
        }
        native::replace_with_copy(i);
        changed = true;
    }
    // A load that only a sign extension reads extends its result itself.
    std::vector<unsigned> uses(f.virtual_registers.size());
    std::vector<machine::Instruction*> loads(uses.size());
    for (auto& block : f.blocks) for (auto& i : block.instructions) {
        for (auto r : i.uses) if (r.kind == machine::RegisterKind::Virtual) ++uses[r.id];
        if (i.opcode == Opcode::Lhz && i.defs[0].kind == machine::RegisterKind::Virtual) loads[i.defs[0].id] = &i;
    }
    for (auto& block : f.blocks) for (auto& i : block.instructions) {
        if (i.opcode != Opcode::Extsh || i.uses[0].kind != machine::RegisterKind::Virtual) continue;
        const auto from = i.uses[0].id;
        if (!loads[from] || uses[from] != 1) continue;
        loads[from]->opcode = Opcode::Lha;
        native::replace_with_copy(i);
        changed = true;
    }
    // CA only connects words of a chain in the same block. The
    // physical output otherwise keeps a dead high word and its inputs.
    for (auto& block : f.blocks) {
        bool carry = false, removed = false;
        for (auto& i : block.instructions | std::views::reverse) {
            if (i.defs.size() != 2 || i.defs.back() != hard(ca)) continue;
            const auto result = i.defs.front();
            const bool extended = !i.uses.empty() && i.uses.back() == hard(ca);
            if (!carry && extended && result.kind == machine::RegisterKind::Virtual && !uses[result.id] &&
                !i.has_side_effects && !i.patch) {
                i = {};
                removed = true;
            } else carry = extended;
        }
        if (removed) {
            std::erase_if(block.instructions, [](const auto& i) {
                return i.kind == InstructionKind::Target && i.opcode.empty();
            });
            changed = true;
        }
    }
    return changed;
}

bool fold_fields(machine::Function& f) {
    bool changed = false;
    std::vector<std::optional<Field>> fields(f.virtual_register_classes.size());
    std::vector<std::optional<std::uint32_t>> constants(fields.size());
    const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
    for (auto& block : f.blocks) {
        bool pending = false;
        for (auto& i : block.instructions) {
            const bool busy = pending;
            if (std::ranges::find(i.uses, cr()) != i.uses.end()) pending = false;
            if (std::ranges::find(i.defs, cr()) != i.defs.end()) pending = true;
            const auto op = decode_opcode(i.opcode);
            if ((op == Opcode::Stb || op == Opcode::Sth || op == Opcode::Sthbrx) && virt(i.uses.front())) {
                const auto& field = fields[i.uses.front().id];
                const auto bits = op == Opcode::Stb ? 8U : 16U;
                if (field && !field->rotation && std::countr_one(field->mask) >= static_cast<int>(bits)) {
                    i.uses.front() = field->source;
                    i.operands.front() = register_operand(field->source);
                    changed = true;
                }
                continue;
            }
            if (i.defs.size() != 1 || !virt(i.defs[0]) || !std::ranges::all_of(i.uses, virt)) continue;
            const auto id = i.defs[0].id;
            if (op == Opcode::MovImmediate) constants[id] = imm(i, 0);
            // Joining the halves of a register pair ORs each with zero.
            if (op == Opcode::Or || op == Opcode::Xor || op == Opcode::And) {
                const auto identity = op == Opcode::And ? ~0U : 0U;
                const auto side = constants[i.uses[0].id] == identity ? 0U : 1U;
                if (constants[i.uses[side].id] == identity) {
                    const auto input = i.uses[1 - side];
                    fields[id] = fields[input.id];
                    constants[id] = constants[input.id];
                    i.uses = {input};
                    native::replace_with_copy(i);
                    changed = true;
                    continue;
                }
            }
            if (op == Opcode::Or) {
                auto a = fields[i.uses[0].id], b = fields[i.uses[1].id];
                if (!a || !b || a->mask != ~b->mask) continue;
                if (a->rotation) std::swap(a, b);
                if (a->rotation || !b->encodable() || a->source.mode != i.defs[0].mode) continue;
                b->write(i, a->source);
                changed = true;
                continue;
            }
            if (op != Opcode::Rlwinm && op != Opcode::And) continue;
            Field field{i.uses[0], 0, 0};
            if (op == Opcode::And) {
                const auto side = constants[i.uses[1].id] ? 1U : 0U;
                const auto mask = constants[i.uses[side].id];
                if (!mask) continue;
                field = {i.uses[1 - side], 0, *mask};
            } else field = {i.uses[0], imm(i, 1), rotate_mask(i)};
            if (auto inner = fields[field.source.id]) {
                const auto mask = field.mask & std::rotl(inner->mask, static_cast<int>(field.rotation));
                Field combined{inner->source, (inner->rotation + field.rotation) & 31, mask};
                if (combined.encodable()) field = combined;
            }
            fields[id] = field;
            if (field.encodable()) {
                if (op == Opcode::Rlwinm && field.source == i.uses[0]) continue;
                field.write(i);
            } else if (!busy && op == Opcode::And && (field.mask <= 65535 || !(field.mask & 65535))) {
                const bool high = field.mask > 65535;
                i.opcode = high ? Opcode::Andis : Opcode::Andi;
                i.uses = {field.source};
                i.operands = {register_operand(field.source), immediate_operand(high ? field.mask >> 16 : field.mask)};
                i.clobbers = {cr()};
            } else continue;
            changed = true;
        }
    }
    return changed;
}

// Wait for immediate masks and inserts to claim their operands first.
bool fold_complements(machine::Function& f) {
    const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
    std::vector<unsigned> reads(f.virtual_registers.size());
    std::vector<const machine::Instruction*> definitions(reads.size());
    for (const auto& block : f.blocks) for (const auto& i : block.instructions) {
        for (auto r : i.uses) if (virt(r)) ++reads[r.id];
        for (auto r : i.live_across_call) if (virt(r)) ++reads[r.id];
        if (i.defs.size() == 1 && virt(i.defs[0]) && !i.patch && std::ranges::all_of(i.uses, virt))
            definitions[i.defs[0].id] = &i;
    }
    const auto source = [&](machine::Register r) {
        return virt(r) && reads[r.id] == 1 ? definitions[r.id] : nullptr;
    };
    bool changed = false;
    for (auto& block : f.blocks) for (auto& i : block.instructions) {
        if (i.patch) continue;
        const auto op = decode_opcode(i.opcode);
        if (op == Opcode::Not) {
            const auto* inner = source(i.uses[0]);
            if (!inner) continue;
            switch (decode_opcode(inner->opcode)) {
            case Opcode::And: i.opcode = Opcode::Nand; break;
            case Opcode::Or: i.opcode = Opcode::Nor; break;
            case Opcode::Xor: i.opcode = Opcode::Eqv; break;
            default: continue;
            }
            i.uses = inner->uses;
            i.operands = inner->operands;
            changed = true;
        } else if (op == Opcode::And || op == Opcode::Or || op == Opcode::Xor) {
            for (unsigned side : {1U, 0U}) {
                const auto* inner = source(i.uses[side]);
                if (!inner || inner->opcode != Opcode::Not) continue;
                i.opcode = op == Opcode::And ? Opcode::Andc : op == Opcode::Or ? Opcode::Orc : Opcode::Eqv;
                i.uses = {i.uses[1 - side], inner->uses[0]};
                i.operands = {register_operand(i.uses[0]), register_operand(i.uses[1])};
                changed = true;
                break;
            }
        }
    }
    return changed;
}

std::optional<native::EqualityBranch> equality_branch(const machine::Block& block) {
    const auto& code = block.instructions;
    if (code.size() < 2 || code.back().kind != InstructionKind::ConditionalBranch) return {};
    const auto& cmp = code[code.size() - 2];
    if ((cmp.opcode != Opcode::Cmpwi && cmp.opcode != Opcode::Cmplwi) || cmp.uses[0].mode.bits > 32 ||
        cmp.uses[0].kind != machine::RegisterKind::Virtual) return {};
    const auto& operands = code.back().operands;
    const auto condition = std::get<machine::ImmediateOperand>(operands[0]).value;
    if ((condition & 3) != 2) return {};
    const auto yes = std::get<machine::BlockOperand>(operands[condition == 2 ? 1 : 2]).target;
    const auto no = std::get<machine::BlockOperand>(operands[condition == 2 ? 2 : 1]).target;
    const auto n = std::get<machine::ImmediateOperand>(cmp.operands[1]).value;
    // The compare reads the whole register of a narrower value too.
    return native::EqualityBranch{cmp.uses[0], static_cast<std::uint32_t>(n), yes, no, {code.size() - 2}, 32};
}

// The range check and the indirect jump have different successors. The
// shared pass has already split off landing blocks for edges with PHIs.
void expand_table(machine::Function& f, const hir::Module& module, std::size_t at, std::size_t index, bool pic) {
    const auto& table = f.jump_tables[index];
    auto& head = f.blocks[at];
    auto dispatch = std::move(head.instructions.back());
    head.instructions.pop_back();
    const auto selector = dispatch.uses.front();
    auto* block = &head;
    const auto make = [&](Opcode op, machine::Register to, std::initializer_list<machine::Register> uses,
                          std::initializer_list<machine::Operand> operands) -> machine::Instruction& {
        auto& i = block->instructions.emplace_back();
        i.opcode = op;
        i.location = dispatch.location;
        i.inline_site = dispatch.inline_site;
        i.defs = {to};
        i.uses = uses;
        i.operands = operands;
        return i;
    };
    auto word = selector;
    word.mode = machine::i32;
    const auto temp = [&] { return native::clone_register(f, word); };
    auto key = selector;
    if (table.base) {
        key = temp();
        const auto delta = static_cast<std::int32_t>(-table.base);
        if (fits(delta)) {
            make(Opcode::Addi, key, {selector},
                 {register_operand(selector), immediate_operand(static_cast<std::uint64_t>(delta))});
        } else {
            const auto base = temp();
            make(Opcode::MovImmediate, base, {}, {immediate_operand(table.base)});
            make(Opcode::Sub, key, {selector, base}, {register_operand(selector), register_operand(base)});
        }
    }
    std::vector<machine::BlockId> destinations;
    for (auto entry : table.entries)
        if (std::ranges::find(destinations, entry) == destinations.end()) destinations.push_back(entry);
    if (table.bounded) {
        if (table.entries.size() <= 65535) {
            make(Opcode::Cmplwi, cr(), {key}, {register_operand(key), immediate_operand(table.entries.size())});
        } else {
            const auto bound = temp();
            make(Opcode::MovImmediate, bound, {}, {immediate_operand(table.entries.size())});
            make(Opcode::Cmplw, cr(), {key, bound}, {register_operand(key), register_operand(bound)});
        }
        machine::Instruction check;
        check.location = dispatch.location;
        check.uses = {cr()};
        check.operands = {immediate_operand(4)};
        block = &native::checked_dispatch(f, head, table, destinations, std::move(check));
    }
    machine::SymbolOperand symbol;
    symbol.name = table_label(module, f, index);
    symbol.jump_table = static_cast<unsigned>(index);
    const auto base = temp();
    const auto offset = temp();
    const auto entry = temp();
    make(Opcode::Rlwinm, offset, {key},
         {register_operand(key), immediate_operand(2), immediate_operand(0), immediate_operand(29)});
    make(Opcode::TableAddress, base, {}, {symbol});
    make(Opcode::Lwz, entry, {base, offset}, {register_operand(base), register_operand(offset)}).may_load = true;
    auto destination = entry;
    if (pic) {
        destination = temp();
        make(Opcode::Add, destination, {base, entry}, {register_operand(base), register_operand(entry)});
    }
    make(Opcode::Mtctr, hard(ctr), {destination}, {register_operand(destination)});
    dispatch.uses = {hard(ctr)};
    dispatch.operands = {register_operand(hard(ctr))};
    for (auto id : destinations) dispatch.operands.push_back(block_operand(id.value));
    block->instructions.push_back(std::move(dispatch));
}

// Keep a hoisted table base in a register for lwzx. Otherwise split
// the relocation over addis and lwz, taking one word off the dispatch.
void lower_table_addresses(machine::Function& f, bool pic) {
    std::optional<machine::Register> got;
    if (pic) {
        for (auto& block : f.blocks) for (auto& i : block.instructions) {
            if (i.opcode == Opcode::GotBase) got = i.defs[0];
        }
        if (!got) {
            for (auto& block : f.blocks) for (auto& i : block.instructions)
                if (!got && i.opcode == Opcode::TableAddress) got = native::clone_register(f, i.defs[0]);
            if (got) insert_got_base(f, *got);
        }
    }
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        for (std::size_t n = 0; n < code.size(); ++n) {
            auto& addr = code[n];
            if (addr.opcode != Opcode::TableAddress) continue;
            const auto base = addr.defs[0];
            const auto symbol = addr.operands[0];
            if (got) {
                addr.opcode = Opcode::GotLoad;
                addr.uses = {*got};
                addr.operands = {register_operand(*got), symbol};
                addr.may_load = true;
                continue;
            }
            auto& next = code[n + 1];
            if (next.opcode == Opcode::Lwz && next.uses.size() == 2 && next.uses[0] == base) {
                const auto offset = next.uses[1];
                addr.opcode = Opcode::Addis;
                addr.uses = {offset};
                addr.operands = {register_operand(offset), symbol};
                next.uses = {base};
                next.operands = {register_operand(base), symbol};
            } else {
                const auto high = native::clone_register(f, base);
                addr.opcode = Opcode::Lis;
                addr.defs = {high};
                machine::Instruction low;
                low.location = addr.location;
                low.opcode = Opcode::Addi;
                low.uses = {high};
                low.defs = {base};
                low.operands = {register_operand(high), symbol};
                ++n;
                code.insert(code.begin() + static_cast<std::ptrdiff_t>(n), std::move(low));
            }
        }
    }
}

// The two inputs of a loop-carried word and the add which steps it.
bool displaced(const machine::Instruction& i) {
    if (!memory(decode_opcode(i.opcode))) return false;
    const unsigned base = i.may_store ? 1 : 0;
    return i.uses.size() > base && std::holds_alternative<machine::ImmediateOperand>(i.operands[base + 1]);
}

struct Induction {
    machine::Instruction* phi;
    machine::Instruction* add;
    machine::Register first, current, next;
    unsigned step;
};

std::vector<Induction> inductions(machine::Block& header, machine::Block& latch) {
    std::vector<Induction> result;
    for (auto& phi : header.instructions) {
        if (phi.opcode != Opcode::Phi || phi.uses.size() != 2 || phi.defs.front().mode.bits != 32) continue;
        const unsigned back = std::get<machine::BlockOperand>(phi.operands.front()).target == latch.id ? 0 : 1;
        const auto current = phi.defs.front(), next = phi.uses[back];
        for (auto& add : latch.instructions) {
            if (add.opcode != Opcode::Addi || add.defs.front() != next || add.uses.front() != current ||
                !std::holds_alternative<machine::ImmediateOperand>(add.operands[1])) continue;
            result.push_back({&phi, &add, phi.uses[1 - back], current, next, imm(add, 1)});
        }
    }
    return result;
}

// A top-tested loop executes its test once more than its body. Counting
// tests, modulo 2^32, handles both zero trips and a full turn of CTR.
bool count_loops(machine::Function& f, bool speed, bool updates) {
    using I = machine::Instruction;
    const auto headers = native::innermost_loop_headers(f);
    const auto depths = native::loop_depths(f);
    std::vector<bool> unsafe(f.blocks.size());
    std::vector<unsigned> uses(f.virtual_registers.size());
    std::vector<const I*> def(uses.size());
    std::vector<machine::BlockId> origin(uses.size());
    const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
    for (const auto& block : f.blocks) {
        const auto loop = headers[block.id.value];
        if (loop) for (auto to : block.successors)
            if (depths[to.value] > depths[block.id.value]) unsafe[*loop] = true;
        for (const auto& i : block.instructions) {
            for (auto r : i.uses) if (virt(r)) ++uses[r.id];
            for (auto r : i.defs) if (virt(r)) {
                def[r.id] = &i;
                origin[r.id] = block.id;
            }
            if (loop && (i.kind == InstructionKind::Call || i.kind == InstructionKind::IndirectBranch ||
                         i.opcode == Opcode::Mtctr || i.opcode == Opcode::Builtin))
                unsafe[*loop] = true;
        }
    }
    const auto constant = [&](auto r) -> std::optional<unsigned> {
        const auto* i = def[r.id];
        if (i && i->opcode == Opcode::MovImmediate) return imm(*i, 0);
        return {};
    };
    // A copy turns a signed count into an unsigned one.
    const auto source_of = [&](machine::Register r) {
        const auto* i = virt(r) ? def[r.id] : nullptr;
        return i && i->kind == InstructionKind::Copy && i->uses.size() == 1 && virt(i->uses[0]) ? i->uses[0] : r;
    };
    std::vector<std::vector<I>> setup(f.blocks.size());
    bool changed = false;
    for (auto& header : f.blocks) {
        const auto h = header.id.value;
        if (headers[h] != h || unsafe[h] || header.predecessors.size() != 2) continue;
        auto entry = header.predecessors[0], back = header.predecessors[1];
        if (headers[entry.value] == h) std::swap(entry, back);
        if (headers[back.value] != h || headers[entry.value] == h || !setup[entry.value].empty()) continue;
        // A conditional edge from another loop can itself be a CTR latch.
        if (depths[entry.value] >= depths[h]) continue;
        auto& latch = f.blocks[back.value];
        auto& pre = f.blocks[entry.value];
        if (pre.instructions.back().kind != InstructionKind::Branch &&
            pre.instructions.back().kind != InstructionKind::ConditionalBranch) continue;
        const bool top = latch.instructions.back().kind == InstructionKind::Branch;
        auto& code = top ? header.instructions : latch.instructions;
        if (code.size() < 2 || code.back().kind != InstructionKind::ConditionalBranch) continue;
        auto& branch = code.back();
        auto& cmp = code[code.size() - 2];
        if (cmp.opcode != Opcode::Cmpwi && cmp.opcode != Opcode::Cmplwi &&
            cmp.opcode != Opcode::Cmpw && cmp.opcode != Opcode::Cmplw) continue;
        const auto test = imm(branch, 0);
        if ((test & 3) != 2) continue;
        const auto ne = std::get<machine::BlockOperand>(branch.operands[test == 6 ? 1 : 2]).target;
        const auto eq = std::get<machine::BlockOperand>(branch.operands[test == 6 ? 2 : 1]).target;
        if (headers[eq.value] == h) continue;
        if (top ? headers[ne.value] != h : ne != header.id) continue;
        // The comparison that lets the loop start only where A differs from B,
        // or from zero.
        const auto guard = [&](machine::Register a, std::optional<machine::Register> b) -> I* {
            auto& before = pre.instructions;
            if (before.size() < 2 || before.back().kind != InstructionKind::ConditionalBranch) return nullptr;
            auto& branch_test = before[before.size() - 2];
            const auto condition = imm(before.back(), 0);
            const bool same = branch_test.opcode == Opcode::Cmpw || branch_test.opcode == Opcode::Cmplw
                ? b && branch_test.uses[0] == a && branch_test.uses[1] == *b
                : (branch_test.opcode == Opcode::Cmpwi || branch_test.opcode == Opcode::Cmplwi) && !b &&
                  branch_test.uses[0] == a && imm(branch_test, 1) == 0;
            return same && (condition & 3) == 2 &&
                   std::get<machine::BlockOperand>(before.back().operands[condition == 6 ? 1 : 2]).target == header.id
                ? &branch_test : nullptr;
        };
        // A comparison with zero there or a block earlier lets it start too, and stays.
        const auto above_zero = [&](machine::Register a) {
            auto at = entry, to = header.id;
            if (pre.instructions.back().kind == InstructionKind::Branch && pre.predecessors.size() == 1) {
                to = at;
                at = pre.predecessors.front();
            }
            const auto& before = f.blocks[at.value].instructions;
            if (before.size() < 2 || before.back().kind != InstructionKind::ConditionalBranch) return false;
            const auto& branch_test = before[before.size() - 2];
            const auto condition = imm(before.back(), 0);
            const bool differs = (condition & 3) == 2, greater = (condition & 3) == 1;
            return (branch_test.opcode == Opcode::Cmpwi || branch_test.opcode == Opcode::Cmplwi) &&
                   source_of(branch_test.uses[0]) == a && imm(branch_test, 1) == 0 && (differs || greater) &&
                   std::get<machine::BlockOperand>(before.back().operands[condition == (differs ? 6U : 1U) ? 1 : 2]).target == to;
        };
        const auto counters = inductions(header, latch);
        for (const auto& iv : counters) {
            if (cmp.uses.front() != (top ? iv.current : iv.next) || !virt(iv.first) || !iv.step) continue;
            if (iv.first.id >= def.size()) continue;
            const bool dedicated = uses[iv.current.id] == 1U + top && uses[iv.next.id] == 1U + !top;
            if (!speed && (!dedicated || iv.step != ~0U)) continue;
            const bool down = iv.step >> 31;
            const auto step = down ? 0U - iv.step : iv.step;
            const auto first = constant(iv.first);
            // What the passes cross, a number or a register's value.
            std::optional<unsigned> distance;
            std::optional<machine::Register> span;
            I* entered = nullptr;
            if (cmp.uses.size() == 1) {
                const auto end = imm(cmp, 1);
                if (first) distance = end - *first;
                else if (down && end == 0) {
                    span = source_of(iv.first);
                    entered = top ? nullptr : guard(iv.first, {});
                }
            } else {
                const auto bound = cmp.uses[1];
                if (!virt(bound) || headers[origin[bound.id].value] == h) continue;
                const auto* limit = def[bound.id];
                const auto* far = down ? def[iv.first.id] : limit;
                const auto near = down ? bound : iv.first;
                if (limit && limit->opcode == Opcode::Addi && limit->uses[0] == iv.first &&
                    std::holds_alternative<machine::ImmediateOperand>(limit->operands[1]))
                    distance = imm(*limit, 1);
                else if (first && constant(bound)) distance = *constant(bound) - *first;
                else if (first == 0 && !down) {
                    span = bound;
                    entered = top ? nullptr : guard(bound, {});
                } else if (far && far->opcode == Opcode::Add)
                    for (const auto side : {0U, 1U}) if (far->uses[side] == near) span = far->uses[1 - side];
                if (span && !top && !entered) entered = guard(iv.first, bound);
            }
            // Only use a distance known to be an exact multiple of the
            // stride. Rounding a misaligned limit could invent an exit.
            unsigned trips = 0, shift = 0;
            if (distance) {
                const auto crossed = down ? 0U - *distance : *distance;
                if (crossed % step) continue;
                trips = crossed / step;
            } else {
                if (!span || !virt(*span) || !std::has_single_bit(step)) continue;
                const auto* scaled = def[span->id];
                if (step > 1 && (!scaled || scaled->opcode != Opcode::Rlwinm || rotate_mask(*scaled) & (step - 1)))
                    continue;
                shift = static_cast<unsigned>(std::countr_zero(step));
            }
            // From zero, CTR and a unit count both take a full turn.
            if (!top && step > 1 && (span ? !entered && !above_zero(*span) : !trips)) continue;
            auto& init = setup[entry.value];
            const auto make = [&](Opcode op, machine::Register dst, std::vector<machine::Register> inputs,
                                  std::vector<machine::Operand> operands) {
                auto& i = init.emplace_back();
                i.location = cmp.location;
                i.opcode = op;
                i.defs = {dst};
                i.uses = std::move(inputs);
                i.operands = std::move(operands);
            };
            auto source = iv.first;
            if (distance) {
                source = native::clone_register(f, iv.current);
                make(Opcode::MovImmediate, source, {}, {immediate_operand(trips + top)});
            } else {
                source = *span;
                if (shift) {
                    const auto& scaled = *def[span->id];
                    const auto tmp = native::clone_register(f, iv.current);
                    const auto mask = rotate_mask(scaled) >> shift;
                    source = scaled.uses[0];
                    make(Opcode::Rlwinm, tmp, {source}, {register_operand(source),
                         immediate_operand((imm(scaled, 1) + 32 - shift) & 31),
                         immediate_operand(static_cast<unsigned>(std::countl_zero(mask))),
                         immediate_operand(31U - static_cast<unsigned>(std::countr_zero(mask)))});
                    source = tmp;
                }
                if (entered) {
                    *entered = {};
                    make(Opcode::Cmpwi, cr(), {source}, {register_operand(source), immediate_operand(0)});
                }
                if (top) {
                    const auto tmp = native::clone_register(f, iv.current);
                    make(Opcode::Addi, tmp, {source}, {register_operand(source), immediate_operand(1)});
                    source = tmp;
                }
            }
            // An exit phi can keep the end address instead of keeping
            // the unadjusted cursor live across an updating access.
            if (speed && updates && !top && header.id == back) {
                for (const auto& cursor : counters) {
                    if (cursor.step != 1 || !virt(cursor.first) || uses[cursor.current.id] != 2 ||
                        uses[cursor.next.id] != 2 ||
                        !std::ranges::any_of(code, [&](const I& i) {
                            return displaced(i) && i.uses[i.may_store ? 1 : 0] == cursor.current;
                        })) continue;
                    for (auto& phi : f.blocks[eq.value].instructions) {
                        if (phi.opcode != Opcode::Phi) break;
                        for (unsigned n = 0; n < phi.uses.size(); ++n) {
                            if (phi.uses[n] != cursor.next ||
                                std::get<machine::BlockOperand>(phi.operands[2 * n]).target != back) continue;
                            const auto end = native::clone_register(f, cursor.current);
                            make(Opcode::Add, end, {cursor.first, source},
                                 {register_operand(cursor.first), register_operand(source)});
                            phi.uses[n] = end;
                            phi.operands[2 * n + 1] = register_operand(end);
                        }
                    }
                }
            }
            make(Opcode::Mtctr, hard(ctr), {source}, {register_operand(source)});
            branch.uses = {hard(ctr)};
            cmp = {};
            if (dedicated) {
                *iv.phi = {};
                *iv.add = {};
            }
            changed = true;
            break;
        }
    }
    if (changed) for (auto& block : f.blocks) {
        auto& code = block.instructions;
        std::erase_if(code, [](const I& i) { return i.kind == InstructionKind::Target && i.opcode.empty(); });
        auto& init = setup[block.id.value];
        if (!init.empty())
            code.insert(code.end() - 1, std::make_move_iterator(init.begin()), std::make_move_iterator(init.end()));
    }
    return changed;
}

// Fold field and element offsets together before choosing a cursor for
// unrolled streams. A symbolic low half must stay paired with its high half.
bool fold_offsets(machine::Function& f) {
    const auto delta = [](const machine::Instruction& i) -> std::optional<unsigned> {
        if (i.opcode == Opcode::Addi && std::holds_alternative<machine::ImmediateOperand>(i.operands.back()))
            return imm(i, 1);
        return {};
    };
    return native::fold_word_offsets(f, delta, displaced, [](const auto& i, auto n) {
        return fits(decode_opcode(i.opcode), n);
    });
}

// PowerPC updates before the access. Bias the initial pointer so the
// first address in the body is exactly one stride away. Use the new
// pointer throughout, leaving the old value dead at the add for coalescing.
bool rebase_updates(machine::Function& f) {
    const auto headers = native::innermost_loop_headers(f);
    std::vector<unsigned> uses(f.virtual_registers.size());
    std::vector<std::vector<std::uint32_t>> loops(f.blocks.size());
    for (const auto& b : f.blocks) {
        if (const auto loop = headers[b.id.value]) loops[*loop].push_back(b.id.value);
        for (const auto& i : b.instructions)
            for (auto r : i.uses) if (r.kind == machine::RegisterKind::Virtual) ++uses[r.id];
    }
    struct Access {
        std::uint32_t block;
        std::size_t at;
        std::int32_t offset;
    };
    struct Move {
        std::uint32_t block;
        std::size_t at, from;
        machine::Instruction step;
    };
    std::optional<Dominance> dominance;
    std::vector<bool> biased(uses.size());
    std::vector<std::pair<machine::BlockId, machine::Instruction>> setup;
    bool changed = false;
    for (auto& header : f.blocks) {
        const auto& loop = loops[header.id.value];
        if (loop.empty() || header.predecessors.size() != 2) continue;
        auto entry = header.predecessors[0], back = header.predecessors[1];
        if (headers[entry.value] == header.id.value) std::swap(entry, back);
        auto& latch = f.blocks[back.value];
        if (headers[back.value] != header.id.value || headers[entry.value] == header.id.value) continue;
        const auto kind = f.blocks[entry.value].instructions.back().kind;
        if (kind != InstructionKind::Branch && kind != InstructionKind::ConditionalBranch) continue;
        std::vector<Move> moves;
        for (const auto& iv : inductions(header, latch)) {
            if (!iv.step || iv.first.kind != machine::RegisterKind::Virtual) continue;
            const auto stride = static_cast<std::int32_t>(iv.step);
            std::vector<Access> accesses;
            for (const auto b : loop) {
                const auto& code = f.blocks[b].instructions;
                for (std::size_t n = 0; n < code.size(); ++n) {
                    const auto& i = code[n];
                    if (!displaced(i)) continue;
                    const auto base = i.may_store ? 1U : 0U;
                    const auto r = i.uses[base];
                    if (r != iv.current && r != iv.next) continue;
                    const auto offset = static_cast<std::int32_t>(imm(i, base + 1));
                    accesses.push_back({b, n, offset + (r == iv.next ? stride : 0)});
                }
            }
            // Account for the backedge and the add. Any other use (also
            // storing the pointer itself) needs the unbiased address.
            if (accesses.empty() || accesses.size() + 2 != uses[iv.current.id] + uses[iv.next.id]) continue;
            // The step goes to an access that every pass runs before the others.
            if (!dominance) {
                dominance.emplace(f.blocks.size(), f.entry.value,
                    [&](unsigned b) -> const auto& { return f.blocks[b].successors; },
                    [&](unsigned b) -> const auto& { return f.blocks[b].predecessors; });
            }
            const auto first = std::ranges::find_if(accesses, [&](const Access& a) {
                return dominance->dominates(a.block, back.value) &&
                       std::ranges::all_of(accesses, [&](const Access& other) {
                           return a.block == other.block ? a.at <= other.at : dominance->dominates(a.block, other.block);
                       });
            });
            if (first == accesses.end()) continue;
            const auto start = first->offset;
            const auto bias = start - stride;
            if (!fits(bias) || !std::ranges::all_of(accesses, [&](const Access& a) {
                    return fits(decode_opcode(f.blocks[a.block].instructions[a.at].opcode), a.offset - start);
                }))
                continue;
            if (bias) {
                const auto initial = native::clone_register(f, iv.current);
                auto& add = setup.emplace_back(entry, *iv.add).second;
                add.uses = {iv.first};
                add.defs = {initial};
                add.operands = {register_operand(iv.first), immediate_operand(static_cast<std::uint64_t>(bias))};
                const unsigned side = std::get<machine::BlockOperand>(iv.phi->operands[0]).target == entry ? 0 : 1;
                iv.phi->uses[side] = initial;
                iv.phi->operands[side * 2 + 1] = register_operand(initial);
                biased[iv.current.id] = biased[iv.next.id] = true;
            }
            for (const auto& access : accesses) {
                auto& i = f.blocks[access.block].instructions[access.at];
                const auto base = i.may_store ? 1U : 0U;
                i.uses[base] = iv.next;
                i.operands[base] = register_operand(iv.next);
                i.operands[base + 1] = immediate_operand(static_cast<std::uint64_t>(access.offset - start), true);
            }
            const auto from = static_cast<std::size_t>(iv.add - latch.instructions.data());
            moves.push_back({first->block, first->at, from, *iv.add});
        }
        if (moves.empty()) continue;
        for (const auto b : loop) {
            if (b != back.value && std::ranges::none_of(moves, [&](const Move& m) { return m.block == b; })) continue;
            auto& code = f.blocks[b].instructions;
            std::vector<machine::Instruction> result;
            for (std::size_t n = 0; n < code.size(); ++n) {
                for (auto& move : moves) if (move.block == b && move.at == n) result.push_back(std::move(move.step));
                if (b != back.value || std::ranges::none_of(moves, [=](const Move& m) { return m.from == n; }))
                    result.push_back(std::move(code[n]));
            }
            code = std::move(result);
        }
        changed = true;
    }
    if (setup.empty()) return changed;
    // A sum formed for the pointer alone takes the bias.
    std::vector<machine::Instruction*> sums(f.virtual_registers.size());
    for (auto& block : f.blocks) for (auto& i : block.instructions)
        if (i.opcode == Opcode::Addi && std::holds_alternative<machine::ImmediateOperand>(i.operands[1]))
            sums[i.defs[0].id] = &i;
    std::erase_if(setup, [&](auto& item) {
        auto& add = item.second;
        const auto from = add.uses[0].id;
        auto* sum = sums[from];
        const auto total = sum ? static_cast<std::int32_t>(imm(*sum, 1) + imm(add, 1)) : 0;
        if (!sum || uses[from] != 1 || !fits(total)) return false;
        sum->defs = add.defs;
        sum->operands[1] = immediate_operand(static_cast<std::uint64_t>(total), true);
        if (!total) native::replace_with_copy(*sum);
        biased[from] = true;
        return true;
    });
    for (auto& [entry, add] : setup) {
        auto& code = f.blocks[entry.value].instructions;
        code.insert(code.end() - 1, std::move(add));
    }
    native::discard_debug_values(f, biased);
    return changed;
}

// lfs and single-precision arithmetic define both lanes. Give the
// producer the pair's virtual register so even an intervening spill
// or call preserves both lanes. An fmr would preserve only lane zero.
bool fold_splats(machine::Function& f) {
    std::vector<machine::Instruction*> definitions(f.virtual_registers.size());
    std::vector<unsigned> uses(definitions.size());
    for (auto& block : f.blocks) for (auto& i : block.instructions) {
        for (auto r : i.uses) if (r.kind == machine::RegisterKind::Virtual) ++uses[r.id];
        if (i.defs.size() != 1 || i.defs[0].kind != machine::RegisterKind::Virtual) continue;
        switch (decode_opcode(i.opcode)) {
        case Opcode::Lfs: case Opcode::Frsp: case Opcode::Fadds: case Opcode::Fsubs:
        case Opcode::Fmuls: case Opcode::Fdivs: definitions[i.defs[0].id] = &i; break;
        default: break;
        }
    }
    std::vector<bool> removed(uses.size());
    bool changed = false;
    for (auto& block : f.blocks) for (auto& i : block.instructions) {
        if (i.opcode != Opcode::PsMerge00 || i.uses[0] != i.uses[1]) continue;
        const auto input = i.uses[0];
        if (input.kind != machine::RegisterKind::Virtual || uses[input.id] != 2 || !definitions[input.id]) continue;
        definitions[input.id]->defs[0] = i.defs[0];
        i = {};
        removed[input.id] = changed = true;
    }
    if (changed) {
        native::discard_debug_values(f, removed);
        for (auto& block : f.blocks)
            std::erase_if(block.instructions, [](const auto& i) {
                return i.kind == InstructionKind::Target && i.opcode.empty();
            });
    }
    return changed;
}

enum class Pass {
    PropagateCopies, EliminateRedundantExpressions, EliminateRedundantLoads, EliminateDeadDefinitions, FormJumpTables,
    FoldFields, EliminateRedundantExtensions, HoistConstants, RotatePhis, CountLoops, FoldOffsets, RebaseUpdates,
    ScheduleValues, FoldSplats, FoldComplements
};
using Stage = native::MachineStage;
constexpr native::MachinePassInfo pass_infos[] = {
    {Pass::PropagateCopies, Stage::Canonicalization, "propagate-copies"},
    {Pass::EliminateRedundantExpressions, Stage::Canonicalization, "eliminate-redundant-expressions"},
    {Pass::EliminateRedundantLoads, Stage::Canonicalization, "eliminate-redundant-loads"},
    {Pass::EliminateDeadDefinitions, Stage::Canonicalization, "eliminate-dead-machine-values"},
    {Pass::FormJumpTables, Stage::ControlFlow, "form-jump-tables"},
    {Pass::FoldFields, Stage::Canonicalization, "fold-fields"},
    {Pass::EliminateRedundantExtensions, Stage::Canonicalization, "eliminate-redundant-extensions"},
    {Pass::HoistConstants, Stage::ControlFlow, "hoist-loop-constants"},
    {Pass::RotatePhis, Stage::ControlFlow, "copy-rotating-phis"},
    {Pass::CountLoops, Stage::ControlFlow, "count-loops"},
    {Pass::FoldOffsets, Stage::Canonicalization, "fold-offsets"},
    {Pass::RebaseUpdates, Stage::InstructionCombining, "rebase-updates"},
    {Pass::ScheduleValues, Stage::Scheduling, "schedule-values"},
    {Pass::FoldSplats, Stage::Canonicalization, "fold-paired-splats"},
    {Pass::FoldComplements, Stage::InstructionCombining, "fold-complements"},
};

} // namespace

std::span<const native::MachinePassInfo> selected_passes() { return pass_infos; }

void optimize_selected(native::FunctionLowering& lowering) {
    const auto& options = lowering.options;
    auto& function = lowering.selected.function;
    native::MachineFunctionPassManager passes;
    // A naked function has few registers at any level: see its offsets below.
    passes.add(pass_infos[0], [&](machine::Function& f) {
        return (options.cprop_registers || lowering.entity.naked) && native::propagate_word_copies(f, Opcode::Phi);
    });
    passes.add(pass_infos[5], [&](machine::Function& f) {
        if (!options.machine_combine || !fold_fields(f)) return false;
        if (options.cprop_registers) (void)native::propagate_word_copies(f, Opcode::Phi);
        return true;
    });
    passes.add(pass_infos[6], [&](machine::Function& f) {
        if (!options.machine_combine || !eliminate_redundant_extensions(f, multiplier_bits(lowering.subtarget))) return false;
        if (options.cprop_registers) (void)native::propagate_word_copies(f, Opcode::Phi);
        return true;
    });
    const auto pure = [](const machine::Instruction& i) {
        const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
        return i.kind == machine::InstructionKind::Target && i.opcode != Opcode::Phi && !i.has_side_effects &&
               !i.may_store && i.defs.size() == 1 && virt(i.defs[0]) && i.clobbers.empty() &&
               std::ranges::all_of(i.uses, virt);
    };
    const auto literal = [](const machine::Instruction& i) {
        return (i.opcode == Opcode::Lfs || i.opcode == Opcode::Lfd) &&
               std::holds_alternative<machine::LiteralPoolOperand>(i.operands.back());
    };
    passes.add(pass_infos[1], [&](machine::Function& f) {
        if (!options.machine_cse) return false;
        const bool changed = native::eliminate_redundant_expressions(f, pure);
        // Once the high halves agree, the loads of the same literal agree too.
        if (changed) (void)native::eliminate_redundant_expressions(f, literal);
        return changed;
    });
    passes.add(pass_infos[2], [&](machine::Function& f) {
        return options.machine_cse && native::eliminate_redundant_loads(f, [&](const auto& i) {
            return i.may_load && pure(i);
        });
    });
    passes.add(pass_infos[10], [&](machine::Function& f) {
        return ((options.machine_combine && options.register_allocation) || lowering.entity.naked) && fold_offsets(f);
    });
    passes.add(pass_infos[14], [&](machine::Function& f) {
        return options.machine_combine && options.register_allocation && fold_complements(f);
    });
    passes.add(pass_infos[3], [&](machine::Function& f) {
        return options.register_allocation && native::eliminate_dead_definitions(f, {}, true);
    });
    passes.add(pass_infos[13], [&](machine::Function& f) {
        return options.machine_combine && options.register_allocation && !lowering.subtarget.vector_widths().empty() &&
               fold_splats(f);
    });
    passes.add(pass_infos[4], [&](machine::Function& f) {
        if (!options.jump_tables || lowering.entity.naked) return false;
        native::JumpTablePolicy policy;
        policy.goal = options.optimize_for;
        policy.costs = table_costs();
        policy.equality_branch = equality_branch;
        policy.max_padded_entries_per_case = 8;
        policy.selector_maximum = [](const auto& block, auto r) -> std::optional<std::uint64_t> {
            for (const auto& i : block.instructions)
                if (i.opcode == Opcode::Rlwinm && i.defs.front() == r) return rotate_mask(i);
            return {};
        };
        policy.is_phi = [](const auto& i) { return i.opcode == Opcode::Phi; };
        policy.is_addressable = [&](auto id) {
            return std::ranges::any_of(f.labels, [&](const auto& label) { return label.block == id; });
        };
        if (!native::form_jump_tables(f, policy)) return false;
        for (std::size_t at = 0; at < f.blocks.size(); ++at) {
            const auto& code = f.blocks[at].instructions;
            if (code.empty()) continue;
            if (auto table = native::jump_table_index(code.back())) expand_table(f, lowering.module, at, *table, options.position_independent);
        }
        if (options.machine_combine && options.register_allocation && fold_fields(f))
            (void)native::eliminate_dead_definitions(f, {}, true);
        return true;
    });
    const auto constant = [](const machine::Instruction& i) {
        return i.opcode == Opcode::MovImmediate || i.opcode == Opcode::Lis || i.opcode == Opcode::TableAddress;
    };
    const auto phi = [](const machine::Instruction& i) { return i.opcode == Opcode::Phi; };
    passes.add(pass_infos[9], [&](machine::Function& f) {
        if (!options.machine_combine || !options.register_allocation || lowering.entity.naked ||
            !count_loops(f, options.optimize_for == OptimizationGoal::Speed, options.peephole2)) return false;
        // The limit of a replaced comparison may have no other reader.
        (void)native::eliminate_dead_definitions(f, {}, true);
        return true;
    });
    passes.add(pass_infos[7], [&](machine::Function& f) {
        if (!options.move_loop_invariants || !options.register_allocation) return false;
        native::LoopConstantPolicy policy;
        policy.is_constant = constant;
        policy.is_address = literal;
        policy.is_phi = phi;
        policy.bank = [&](machine::Register r) -> std::optional<unsigned> {
            if (r.kind != machine::RegisterKind::Virtual) return {};
            return f.virtual_register_classes[r.id] == machine::VirtualRegisterClass::Floating ? 1U : 0U;
        };
        for (const auto& bank : lowering.file.classes) {
            unsigned colors = 0;
            for (const auto color : bank.order) if (lowering.file.available(color)) ++colors;
            policy.colors.push_back(colors);
            policy.capacity.push_back(colors > 3 ? colors - 3 : 0);
        }
        policy.prioritize_latch = options.optimize_for == OptimizationGoal::Speed;
        if (policy.prioritize_latch && !f.jump_tables.empty()) {
            // Even a reload can overlap extraction of the index, unlike
            // adding the high half to the index on every trip.
            policy.price_backedges = true;
            policy.profitable_split = [](const auto& i, const auto&, const auto&, auto) {
                return i.opcode == Opcode::TableAddress;
            };
        }
        if (!native::hoist_loop_constants(f, policy)) return false;
        if (options.machine_cse) (void)native::eliminate_redundant_expressions(f, constant);
        return true;
    });
    passes.add(pass_infos[8], [&](machine::Function& f) {
        return options.schedule_insns && options.register_allocation &&
               native::copy_rotating_phis(f, phi, native::clone_register);
    });
    passes.add(pass_infos[11], [&](machine::Function& f) {
        return options.peephole2 && options.register_allocation && options.optimize_for == OptimizationGoal::Speed &&
               rebase_updates(f);
    });
    passes.add(pass_infos[12], [&](machine::Function&) {
        return options.schedule_insns && options.register_allocation && !lowering.entity.naked &&
               options.optimize_for == OptimizationGoal::Speed && schedule_values(lowering);
    });
    (void)passes.run(function, lowering.printer, lowering.diagnostics, phi);
    if (!function.jump_tables.empty()) lower_table_addresses(function, options.position_independent);

    // A zero RA field substitutes zero for r0. Constrain only that input.
    for (auto& block : function.blocks) for (auto& i : block.instructions) {
        const auto op = decode_opcode(i.opcode);
        if (op == Opcode::WordCopy) {
            using C = machine::OperandConstraint;
            for (std::uint16_t n = 0; n < 2; ++n)
                i.constraints.push_back({C::Role::Use, n, C::Kind::Subset, 1, {}});
            continue;
        }
        if (op != Opcode::Addi && op != Opcode::Addis && op != Opcode::PatchLoad &&
            op != Opcode::InitialExec && op != Opcode::GotLoad && !memory(op) && !indexed_memory(op)) continue;
        const std::uint16_t base = i.may_store ? 1 : 0;
        if (base >= i.uses.size() || (indexed_memory(op) && i.uses.size() == base + 1U)) continue;
        using C = machine::OperandConstraint;
        i.constraints.push_back({C::Role::Use, base, C::Kind::Subset, 1, {}});
    }
}

void optimize_allocated(machine::Function& function, const CompilerOptions& options) {
    if (!options.register_allocation) return;
    if (!options.reorder_blocks) return;
    (void)native::thread_jumps(function);
    (void)native::schedule_block_layout(function, options.optimize_for);
    const bool speed = options.optimize_for == OptimizationGoal::Speed;
    constexpr native::BranchTests tests{[](const machine::Instruction& i) {
        return i.opcode == Opcode::Cmpwi || i.opcode == Opcode::Cmplwi ||
               i.opcode == Opcode::Cmpw || i.opcode == Opcode::Cmplw;
    }, [](machine::Instruction& i) { std::get<machine::ImmediateOperand>(i.operands[0]).value ^= 4; }};
    if (speed) (void)native::duplicate_tests(function, native::TestPlacement::Fallthrough, tests);
    native::improve_fallthroughs(function, speed, tests);
    if (speed) (void)native::duplicate_tests(function, native::TestPlacement::NestedEntryWithCompare, tests);
}

void elide_copies(machine::Function& f) {
    const auto full_copy = [](const machine::Instruction& i) {
        // Reading lane zero does not make both pairs interchangeable.
        return native::plain_copy(i) && i.clobbers.empty() && i.defs[0].id < 64 && i.uses[0].id < 64 &&
               (i.uses[0].mode.bits != pair_bits || i.defs[0].mode.bits == pair_bits);
    };
    const auto barrier = [](const machine::Instruction& i) {
        return i.kind == InstructionKind::Call || i.opcode == Opcode::Builtin || i.opcode == Opcode::LocalLabel;
    };
    native::elide_redundant_physical_copies(f, {64, full_copy, barrier});
}

void share_tails(machine::Function& function, bool speed) {
    native::CrossjumpPolicy policy;
    policy.is_phi = [](const auto& i) { return i.opcode == Opcode::Phi; };
    policy.eligible = [](const auto& i) {
        return i.kind != InstructionKind::Scratch && i.opcode != Opcode::Builtin;
    };
    policy.condition_is_pure = [](const auto&) { return true; };
    // A return also gives the frame back. At size goals prefer a single exit
    // even if a jump costs as much. A predecessor may still fall through to it.
    const auto teardown = speed && function.frame.program ? function.frame.program->epilogue.size() : 1U;
    policy.instruction_cost = [=](const auto& i) {
        return i.kind == InstructionKind::Return ? static_cast<unsigned>(1U + teardown) : 1U;
    };
    if (speed) native::share_rare_tails(policy, function);
    (void)native::crossjump_allocated_tails(function, policy);
}

void fold_updates(machine::Function& function) {
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        for (std::size_t n = 1; n < code.size(); ++n) {
            auto& i = code[n];
            if (!displaced(i) || i.frame_effect) continue;
            // An expanded record copy can leave its location anchor
            // between the address calculation and the first word.
            auto first = n;
            while (first && code[first - 1].opcode == Opcode::DebugAnchor) --first;
            if (!first) continue;
            auto& add = code[first - 1];
            if (add.opcode != Opcode::Addi ||
                add.frame_effect || add.defs[0] != add.uses[0] || add.defs[0].id == stack_pointer ||
                !std::holds_alternative<machine::ImmediateOperand>(add.operands.back()) ||
                !fits(decode_opcode(i.opcode), static_cast<std::int32_t>(imm(add, 1)))) continue;
            const auto base = i.may_store ? 1U : 0U;
            const auto r = i.uses[base];
            const auto data = i.may_store ? i.uses[0] : i.defs[0];
            if (add.defs[0] != r || !r.id || r.id == data.id || imm(i, base + 1)) continue;
            i.defs.push_back(r);
            i.operands[base + 1] = add.operands.back();
            if (!function.debug_states.empty()) {
                // The base does not hold its new value until the transfer.
                const auto run = std::span(code).subspan(first, n - first + 1);
                native::restrict_locations(function, {&run, 1});
            }
            add = {};
        }
        std::erase_if(code, [](const auto& i) { return i.kind == InstructionKind::Target && i.opcode.empty(); });
    }
}

// The four FP outcomes are exclusive. For an ordered <= or >=, branch
// on either accepted outcome (or on the other two after inversion)
// rather than waiting for the serialized CR operation.
void branch_on_outcomes(machine::Function& function) {
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        for (std::size_t n = 1; n < code.size(); ++n) {
            auto& combine = code[n - 1];
            auto& branch = code[n];
            if (combine.opcode != Opcode::Cror || branch.opcode != Opcode::Bc) continue;
            const auto bit = imm(combine, 0);
            const auto test = imm(branch, 0);
            if ((test & 3) != bit) continue;
            const bool invert = test & 4;
            combine.opcode = Opcode::Bc;
            combine.defs.clear();
            combine.operands = {immediate_operand(bit ^ invert), branch.operands[1]};
            branch.operands[0] = immediate_operand(invert ? 3 : 2);
        }
    }
}

void reuse_integer_flags(machine::Function& function) {
    using Effect = native::FlagEffect;
    const auto effect = [](const machine::Instruction& i) {
        const auto op = decode_opcode(i.opcode);
        // Like a phi after edge copies, an anchor emits nothing. Its
        // definitions track variable locations, including an elided
        // self-copy, and cannot invalidate a physical result.
        if (op == Opcode::DebugAnchor) return Effect::Phi;
        if (op == Opcode::B || op == Opcode::Bc || op == Opcode::Blr) return Effect::Transfer;
        if (i.kind != InstructionKind::Target || op == Opcode::LocalLabel || op == Opcode::Builtin ||
            op == Opcode::Bl || op == Opcode::Bctrl) return Effect::Barrier;
        if (op == Opcode::Cmpwi && !imm(i, 1)) return Effect::Zero;
        if (op == Opcode::Cmpw || op == Opcode::Cmplw || op == Opcode::Cmpwi || op == Opcode::Cmplwi)
            return Effect::Compare;
        if ((op >= Opcode::MrRecord && op <= Opcode::CntlzwRecord) || op == Opcode::Andi || op == Opcode::Andis)
            return Effect::Result;
        if (std::ranges::find(i.defs, cr()) != i.defs.end() ||
            std::ranges::find(i.clobbers, cr()) != i.clobbers.end()) return Effect::Barrier;
        return Effect::Preserve;
    };
    const auto record = [](Opcode op) {
        switch (op) {
        case Opcode::Mr: return Opcode::MrRecord;
        case Opcode::Add: return Opcode::AddRecord;
        case Opcode::Sub: return Opcode::SubRecord;
        case Opcode::Neg: return Opcode::NegRecord;
        case Opcode::Mullw: return Opcode::MullwRecord;
        case Opcode::And: return Opcode::AndRecord;
        case Opcode::Or: return Opcode::OrRecord;
        case Opcode::Xor: return Opcode::XorRecord;
        case Opcode::Andc: return Opcode::AndcRecord;
        case Opcode::Orc: return Opcode::OrcRecord;
        case Opcode::Nor: return Opcode::NorRecord;
        case Opcode::Nand: return Opcode::NandRecord;
        case Opcode::Eqv: return Opcode::EqvRecord;
        case Opcode::Not: return Opcode::NotRecord;
        case Opcode::Slw: return Opcode::SlwRecord;
        case Opcode::Srw: return Opcode::SrwRecord;
        case Opcode::Sraw: return Opcode::SrawRecord;
        case Opcode::Srawi: return Opcode::SrawiRecord;
        case Opcode::Rlwinm: return Opcode::RlwinmRecord;
        case Opcode::Rlwimi: return Opcode::RlwimiRecord;
        case Opcode::Rlwnm: return Opcode::RlwnmRecord;
        case Opcode::Extsb: return Opcode::ExtsbRecord;
        case Opcode::Extsh: return Opcode::ExtshRecord;
        case Opcode::Cntlzw: return Opcode::CntlzwRecord;
        default: return Opcode::None;
        }
    };
    // Record only in the interval where the compare kills CR0 before
    // anyone reads it. A flag-setting add immediate would also kill CA.
    for (auto& block : function.blocks) {
        machine::Instruction* zero = nullptr;
        for (auto& i : block.instructions | std::views::reverse) {
            const auto kind = effect(i);
            if (kind == Effect::Phi) continue;
            if (kind == Effect::Zero) zero = &i;
            else if (kind != Effect::Preserve || i.frame_effect || i.patch || i.local_program ||
                     std::ranges::find(i.uses, cr()) != i.uses.end()) zero = nullptr;
            else if (zero) {
                const auto input = zero->uses.front();
                const auto aliases = [&](auto r) { return r.id == input.id; };
                if (std::ranges::any_of(i.clobbers, aliases)) zero = nullptr;
                else if (std::ranges::any_of(i.defs, aliases)) {
                    const auto form = record(decode_opcode(i.opcode));
                    if (form != Opcode::None && i.defs.front() == input) {
                        i.opcode = form;
                        i.defs.push_back(cr());
                    }
                    zero = nullptr;
                }
            }
        }
    }
    const auto rewrite = [](machine::Instruction& reader, native::FlagRelation relation) {
        if (reader.opcode != Opcode::Bc) return false;
        auto& test = std::get<machine::ImmediateOperand>(reader.operands[0]).value;
        if (relation == native::FlagRelation::Swapped && !(test & 2)) test ^= 1;
        return true;
    };
    native::reuse_flags(function, {cr(), Opcode::DebugAnchor, effect, rewrite});
}

} // namespace cross::powerpc
