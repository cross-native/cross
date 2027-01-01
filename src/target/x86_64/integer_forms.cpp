// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/integer_forms.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/flag_reuse.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/variable_locations.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/assembly_emitter.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/expansion_audit.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/jump_tables.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/simd_selection.hpp"
#include "target/x86_64/symbols.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

// Whether one or two LEAs form `base + index * scale`. Other scales take a
// shift or a multiplication, which change the flags.
bool scaled_by_lea(std::uint64_t scale, const CompilerOptions& options, const Subtarget& subtarget) {
    if (scale <= 8 && std::has_single_bit(scale)) return true;
    const auto shift = std::countr_zero(scale);
    return options.machine_combine && options.optimize_for == OptimizationGoal::Speed &&
        shift <= 3 && (scale >> shift) <= 9 && std::has_single_bit((scale >> shift) - 1) &&
        subtarget.latency(Instruction::Leaq) < subtarget.latency(Instruction::Imulq);
}

std::optional<AssemblyEmitter::IntegerAddress> AssemblyEmitter::integer_address(const machine::Function& function,
                                                    const machine::Instruction& op, bool indexed) {
    const auto reg = [&](unsigned i) -> std::optional<machine::Register> {
        const auto unit = register_unit(function, op.uses[i]);
        if (!unit) return {};
        return machine::Register::physical_register({static_cast<unsigned>(*unit)}, machine::i64);
    };
    const auto at = op.uses.size();
    if (at != 1U + indexed + op.may_store || op.operands.size() < at + indexed ||
        op.operands.size() > at + indexed + 1) return {};
    const auto base = reg(0);
    if (!base) return {};
    const auto disp = pointer_displacement(op, at + indexed);
    IntegerAddress address{machine::FrameAddressOperand{*base, static_cast<std::int32_t>(disp)}};
    if (indexed) {
        address.index = reg(1);
        if (!address.index) return {};
        address.scale = static_cast<unsigned>(std::get<machine::ImmediateOperand>(op.operands[at]).value);
    }
    return address;
}

std::optional<AssemblyEmitter::IntegerLoad> AssemblyEmitter::integer_load(const machine::Function& function,
                                               const machine::Instruction& load) {
    if (!load.may_load || load.may_store || load.has_side_effects || load.is_volatile_access ||
        load.patch || load.defs.empty() || load.uses.size() > 2 || !load.clobbers.empty()) return {};
    const auto result = register_unit(function, load.defs.front());
    if (!result) return {};
    if (load.opcode == Opcode::ScalarPointerLoad || load.opcode == Opcode::ScalarIndexedLoad) {
        const auto address = integer_address(function, load, load.opcode == Opcode::ScalarIndexedLoad);
        if (!address) return {};
        return IntegerLoad{*address, load.defs.front().mode.bits, *result};
    }
    if (load.opcode == Opcode::ScalarFoldedLoad) {
        // The result, the base, an index with its scale, the displacement.
        const auto reg = [&](unsigned i) -> std::optional<machine::Register> {
            const auto unit = register_unit(function, load.uses[i]);
            if (!unit) return {};
            return machine::Register::physical_register({static_cast<unsigned>(*unit)}, machine::i64);
        };
        const auto base = reg(0);
        if (!base) return {};
        IntegerAddress address{machine::FrameAddressOperand{
            *base, static_cast<std::int32_t>(std::get<machine::ImmediateOperand>(load.operands.back()).value)}};
        if (load.uses.size() == 2) {
            address.index = reg(1);
            if (!address.index) return {};
            address.scale = static_cast<unsigned>(std::get<machine::ImmediateOperand>(load.operands[3]).value);
        }
        return IntegerLoad{address, load.defs.front().mode.bits, *result};
    }
    if (load.opcode == Opcode::SpillRestore && load.operands.size() == 1 &&
        std::holds_alternative<machine::StackSlotOperand>(load.operands.front())) {
        const auto bits = load.defs.front().mode.bits;
        if (bits == 32 || bits == 64) return IntegerLoad{{load.operands.front()}, bits, *result};
        return {};
    }
    if (load.operands.size() != 2 && load.operands.size() != 4) return {};
    IntegerAddress address{load.operands.front()};
    if (load.operands.size() == 4) {
        if (!std::holds_alternative<machine::FrameAddressOperand>(address.operand)) return {};
        address.index = std::get<machine::RegisterOperand>(load.operands[1]).value;
        address.scale = static_cast<unsigned>(std::get<machine::ImmediateOperand>(load.operands[2]).value);
    } else if (!std::holds_alternative<machine::FrameAddressOperand>(address.operand) &&
               (!load.uses.empty() || (!std::holds_alternative<machine::SymbolOperand>(address.operand) &&
                                      !std::holds_alternative<machine::StackSlotOperand>(address.operand)))) return {};
    const auto access = [&](unsigned bits) { return IntegerLoad{address, bits, *result}; };
    if (load.opcode == Opcode::ScalarMovsbl || load.opcode == Opcode::SimdMovsbq)
        return IntegerLoad{address, 8, *result, true};
    if (load.opcode == Opcode::ScalarMovswl || load.opcode == Opcode::SimdMovswq)
        return IntegerLoad{address, 16, *result, true};
    if (load.opcode == Opcode::FrameMovzbl || load.opcode == Opcode::SimdMovzbq)
        return IntegerLoad{address, 8, *result, false, true};
    if (load.opcode == Opcode::SimdMovzwl || load.opcode == Opcode::SimdMovzwq)
        return IntegerLoad{address, 16, *result, false, true};
    if (load.opcode == Opcode::SimdMovl) return access(32);
    if (load.opcode == Opcode::SimdMovq) return access(64);
    return {};
}

std::optional<AssemblyEmitter::LoadedOperand> AssemblyEmitter::loaded_operand(const machine::Function& function,
                                                   const machine::Instruction& load) {
    using O = Opcode;
    if (!load.may_load || load.may_store || load.has_side_effects || load.is_volatile_access ||
        load.patch || load.defs.empty() || !load.clobbers.empty() || load.operands.empty()) return {};
    const auto result = register_unit(function, load.defs.front());
    if (!result) return {};
    const auto physical = [&](machine::Register reg) {
        return machine::Register::physical_register(
            {static_cast<unsigned>(*register_unit(function, reg))}, machine::i64);
    };
    LoadedOperand input{{}, {}, *result, 32, true};
    switch (decode_opcode(load.opcode)) {
    case O::SimdLiteralLoadSd: input.bits = 64; [[fallthrough]];
    case O::SimdLiteralLoadSs: input.constant = true; break;
    case O::SimdMovsd: case O::ScalarVmovsd: input.bits = 64; break;
    case O::SimdMovss: case O::ScalarVmovss: break;
    case O::SimdMovq: input.bits = 64; [[fallthrough]];
    case O::SimdMovl: input.floating = false; break;
    case O::ScalarPointerLoad:
        input.floating = false;
        input.bits = load.defs.front().mode.bits;
        if (load.operands.size() > 2 || (input.bits != 32 && input.bits != 64)) return {};
        input.uses = {physical(load.uses.front())};
        input.operands = {machine::FrameAddressOperand{
            input.uses.front(), static_cast<std::int32_t>(pointer_displacement(load, 1))}};
        return input;
    case O::SpillRestore: {
        const auto* view = canonical_storage_view({static_cast<std::uint32_t>(*result)});
        input.bits = load.defs.front().mode.bits;
        input.floating = view && view->register_class == RegisterClass::simd;
        if ((input.bits != 32 && input.bits != 64) || load.operands.size() != 1) return {};
        input.operands = load.operands;
        input.uses = load.uses;
        return input;
    }
    case O::ScalarIndexedMovsd: input.bits = 64; [[fallthrough]];
    case O::ScalarIndexedMovss: {
        const auto offset = std::get<machine::ImmediateOperand>(load.operands.back()).value;
        const auto base = std::get<machine::RegisterOperand>(load.operands[1]).value;
        input.uses = load.uses;
        input.operands = {machine::FrameAddressOperand{base, static_cast<std::int32_t>(offset)}};
        if (load.operands.size() == 5)
            input.operands.insert(input.operands.end(), {load.operands[2], load.operands[3]});
        return input;
    }
    default: return {};
    }
    if (load.operands.size() != 2 || std::holds_alternative<machine::RegisterOperand>(load.operands[0]) ||
        std::holds_alternative<machine::ImmediateOperand>(load.operands[0])) return {};
    input.operands = {load.operands[0]};
    input.uses = load.uses;
    return input;
}

// Whether the instruction takes a memory operand of this kind first.
bool AssemblyEmitter::reads_memory_first(const machine::Instruction& op, const LoadedOperand& input) {
    using O = Opcode;
    const bool wide = input.bits == 64;
    const auto is = [&](O narrow, O full) { return op.opcode == (wide ? full : narrow); };
    if (!input.floating)
        return input.operands.size() == 1 &&
            (is(O::SimdAddl, O::SimdAddq) || is(O::SimdSubl, O::SimdSubq) || is(O::SimdAndl, O::SimdAndq) ||
             is(O::SimdOrl, O::SimdOrq) || is(O::SimdXorl, O::SimdXorq) ||
             is(O::ScalarImull, O::SimdImulq) || is(O::SimdCmpl, O::SimdCmpq) ||
             is(O::ScalarCvtsi2ssl, O::SimdCvtsi2ssq) || is(O::ScalarCvtsi2sdl, O::SimdCvtsi2sdq) ||
             is(O::ScalarVcvtsi2ssl, O::ScalarVcvtsi2ssq) || is(O::ScalarVcvtsi2sdl, O::ScalarVcvtsi2sdq));
    if (is(O::SimdAddss, O::SimdAddsd) || is(O::SimdSubss, O::SimdSubsd) || is(O::SimdMulss, O::SimdMulsd) ||
        is(O::SimdDivss, O::SimdDivsd) || is(O::ScalarVaddss, O::ScalarVaddsd) ||
        is(O::ScalarVsubss, O::ScalarVsubsd) || is(O::ScalarVmulss, O::ScalarVmulsd) ||
        is(O::ScalarVdivss, O::ScalarVdivsd)) return true;
    return input.operands.size() == 1 &&
        (is(O::ScalarMinss, O::ScalarMinsd) || is(O::ScalarMaxss, O::ScalarMaxsd) ||
         is(O::ScalarVminss, O::ScalarVminsd) || is(O::ScalarVmaxss, O::ScalarVmaxsd) ||
         is(O::SimdComiss, O::SimdComisd) || is(O::SimdUcomiss, O::SimdUcomisd) ||
         is(O::SimdVcomiss, O::SimdVcomisd) || is(O::ScalarVucomiss, O::ScalarVucomisd));
}

// Whether a quiet comparison only decides equality, so that its operands
// may change places.
bool AssemblyEmitter::tests_equality(std::span<const machine::Instruction> code, std::size_t i) {
    using O = Opcode;
    const auto opcode = code[i].opcode;
    if (opcode != O::SimdUcomiss && opcode != O::SimdUcomisd && opcode != O::ScalarVucomiss &&
        opcode != O::ScalarVucomisd) return false;
    const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
    for (const auto& reader : code.subspan(i + 1)) {
        if (std::ranges::find(reader.uses, flags) != reader.uses.end()) {
            const auto predicate = reader.condition_predicate;
            if (predicate != O::FlagsEq && predicate != O::FlagsNe && predicate != O::FlagsParity &&
                predicate != O::FlagsNotParity && predicate != O::FlagsFloatEq && predicate != O::FlagsFloatNe)
                return false;
        }
        if (std::ranges::find(reader.defs, flags) != reader.defs.end() ||
            std::ranges::find(reader.clobbers, flags) != reader.clobbers.end() ||
            reader.kind != machine::InstructionKind::Target) return true;
    }
    return true;
}

// Finds the load of the register that the instruction at I reads first
// and nothing later, and makes its memory the operand. Nothing in between
// may write that memory, the address or the register, or read it.
std::optional<std::size_t> AssemblyEmitter::fold_loaded_operand(const machine::Function& function,
                                                      std::vector<machine::Instruction>& code, std::size_t i,
                                                      const std::vector<bool>& removed,
                                                      const native::LiveSet& after) {
    auto& op = code[i];
    const auto unit = [&](machine::Register reg) { return register_unit(function, reg); };
    if (op.operands.size() < 2 || op.may_load || op.may_store || op.patch || op.has_side_effects) return {};
    const auto* first = std::get_if<machine::RegisterOperand>(&op.operands.front());
    const auto reg = first ? unit(first->value) : std::nullopt;
    if (!reg || after.contains(*reg)) return {};
    const auto same = [&](machine::Register other) { return unit(other) == reg; };
    if (std::ranges::count_if(op.uses, same) != 1 || std::ranges::any_of(op.defs, same)) return {};
    std::vector<std::size_t> written;
    bool stores = false;
    for (std::size_t k = i; k-- > 0 && i - k <= 64;) {
        if (removed[k]) continue;
        const auto& between = code[k];
        if (std::ranges::any_of(between.defs, same) || std::ranges::any_of(between.clobbers, same)) {
            // Another name of the value is no write.
            if (between.opcode == Opcode::IntrinsicNoop && std::ranges::all_of(between.uses, same) &&
                !between.uses.empty()) continue;
            const auto input = loaded_operand(function, between);
            if (!input || input->result != *reg || !reads_memory_first(op, *input) ||
                (stores && !input->constant) || std::ranges::any_of(input->uses, [&](auto use) {
                    const auto id = unit(use);
                    return id && std::ranges::find(written, *id) != written.end();
                })) return {};
            const auto at = std::ranges::find_if(op.uses, same) - op.uses.begin();
            op.uses.erase(op.uses.begin() + at);
            for (auto& tie : op.ties) if (tie.use > at) --tie.use;
            op.uses.insert(op.uses.end(), input->uses.begin(), input->uses.end());
            op.operands.front() = input->operands.front();
            op.operands.insert(op.operands.begin() + 1, input->operands.begin() + 1, input->operands.end());
            op.may_load = true;
            op.may_trap |= between.may_trap;
            op.memory = between.memory;
            return k;
        }
        if (std::ranges::any_of(between.uses, same) || between.kind != machine::InstructionKind::Target) return {};
        stores = stores || between.may_store || between.has_side_effects || between.is_volatile_access;
        for (const auto* writes : {&between.defs, &between.clobbers})
            for (const auto other : *writes)
                if (const auto id = unit(other)) written.push_back(*id);
    }
    return {};
}

// Lets an access name the symbol whose address its base register holds,
// relative to RIP or to the thread pointer, or with a signed disp32 when
// it has an index.
bool AssemblyEmitter::name_base_symbol(const machine::Function& function, machine::Instruction& op, std::size_t base,
                      const machine::SymbolOperand& symbol, bool absolute) const {
    using O = Opcode;
    if (op.kind != machine::InstructionKind::Target || op.patch || op.frame_effect) return false;
    const auto is_base = [&](machine::Register reg) { return register_unit(function, reg) == base; };
    if (std::ranges::count_if(op.uses, is_base) != 1) return false;
    const auto holds = [&](std::size_t i) {
        const auto* reg = i < op.operands.size() ? std::get_if<machine::RegisterOperand>(&op.operands[i]) : nullptr;
        return reg && is_base(reg->value);
    };
    const auto offset = [&](std::size_t i) {
        return i < op.operands.size()
            ? static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(op.operands[i]).value) : 0;
    };
    auto named = symbol;
    const bool thread = thread_relative(symbol);
    if (thread) {
        // Only memory operands add the segment.
        if (lea_form(op.opcode) || op.opcode == O::ScalarIndexedPointer ||
            (!op.may_load && !op.may_store)) return false;
        absolute = false;
    } else {
        named.relocation = {};
    }
    if (absolute && (op.opcode == O::ScalarLeaqIndexed || op.opcode == O::ScalarIndexedPointer) &&
        op.operands.size() == 5) {
        // Without a scale either register can be the base.
        if (!holds(0) && offset(2) == 1) std::swap(op.operands[0], op.operands[1]);
    }
    if (absolute && op.opcode == O::ScalarPointerStore && op.operands.size() <= 3 && holds(1) &&
        op.uses.back().mode.bits == 64) {
        // The address itself is stored: MOV sign-extends its low half.
        named.relocation.value = static_cast<std::uint16_t>(AddressRelocation::Absolute);
        if (std::holds_alternative<machine::SymbolOperand>(op.operands[0])) {
            op.opcode = O::SimdMovq;
            op.operands = {std::move(named), op.operands[0]};
            op.uses.clear();
            return true;
        }
        op.opcode = O::ScalarIndexedMovq;
        const auto address = machine::Register::physical_register(
            {static_cast<unsigned>(*register_unit(function, op.uses.front()))}, machine::i64);
        op.operands = {std::move(named), register_operand(address), immediate_operand(
            static_cast<std::uint64_t>(offset(2)), 0, machine::i64, true)};
        op.uses = {address};
        return true;
    }
    if (absolute && op.operands.size() == 2 && holds(0) &&
        ((op.opcode == O::SimdMovq && op.may_store) || op.opcode == O::SimdCmpq || op.opcode == O::SimdAddq)) {
        named.relocation.value = static_cast<std::uint16_t>(AddressRelocation::Absolute);
        op.operands[0] = std::move(named);
        const auto use = std::ranges::find_if(op.uses, is_base) - op.uses.begin();
        op.uses.erase(op.uses.begin() + use);
        for (auto& tie : op.ties) if (tie.use > use) --tie.use;
        return true;
    }
    std::size_t at = 0;
    bool indexed = false;
    std::optional<std::size_t> displacement;
    switch (decode_opcode(op.opcode)) {
    case O::ScalarPointerLoad: displacement = 1; break;
    case O::ScalarPointerStore: displacement = 2; break;
    case O::ScalarIndexedLoad: displacement = 3; indexed = true; break;
    case O::ScalarIndexedStore: displacement = 4; indexed = true; break;
    case O::ScalarLeaqIndexed: case O::ScalarIndexedPointer: displacement = 3; indexed = true; break;
    case O::ScalarFoldedAdd: case O::ScalarFoldedSub: case O::ScalarFoldedMul: case O::ScalarFoldedAnd:
    case O::ScalarFoldedOr: case O::ScalarFoldedXor:
    case O::ScalarIndexedMovb: case O::ScalarIndexedMovw: case O::ScalarIndexedMovl: case O::ScalarIndexedMovq:
    case O::ScalarIndexedMovss: case O::ScalarIndexedMovsd:
    case O::SimdMemoryMovdqu: case O::SimdMemoryMovdqu64: case O::SimdMemoryVmovdqu:
    case O::SimdMemoryCmpB: case O::SimdMemoryCmpW: case O::SimdMemoryCmpL: case O::SimdMemoryCmpQ:
        at = 1;
        displacement = op.operands.size() - 1;
        indexed = op.operands.size() == 5;
        break;
    default: {
        if (!explicit_simd_form(op.opcode)) return false;
        const auto address = std::ranges::find_if(op.operands, [&](const auto& operand) {
            const auto* frame = std::get_if<machine::FrameAddressOperand>(&operand);
            return frame && is_base(frame->base);
        });
        if (address == op.operands.end()) return false;
        at = static_cast<std::size_t>(address - op.operands.begin());
        named.addend += std::get<machine::FrameAddressOperand>(*address).offset;
        indexed = op.operands.size() >= at + 3 &&
            std::holds_alternative<machine::RegisterOperand>(op.operands[at + 1]) &&
            std::holds_alternative<machine::ImmediateOperand>(op.operands[at + 2]);
        break;
    }
    }
    if (displacement) {
        if (!holds(at)) return false;
        named.addend += offset(*displacement);
        if (*displacement < op.operands.size()) op.operands[*displacement] = immediate_operand(0, 0, machine::i64);
    }
    if ((indexed && !absolute && !thread) || named.addend < -(1 << 16) || named.addend > (1 << 24)) return false;
    if (absolute && op.opcode == O::FrameLea && op.operands.size() == 2 && options_.peephole2) {
        // Forms the address like that of the symbol, so it can fold too.
        named.relocation.value = static_cast<std::uint16_t>(AddressRelocation::Absolute);
        auto& dest = std::get<machine::RegisterOperand>(op.operands[1]).value;
        for (auto& def : op.defs) if (def == dest) def.mode = machine::i32;
        dest.mode = machine::i32;
        op.opcode = O::RelocMovl;
        op.may_load = false;
    }
    op.operands[at] = std::move(named);
    const auto use = std::ranges::find_if(op.uses, is_base) - op.uses.begin();
    op.uses.erase(op.uses.begin() + use);
    for (auto& tie : op.ties) if (tie.use > use) --tie.use;
    return true;
}

// The address of a symbol in a register, when the block's accesses that
// read it can all name the symbol. Returns the number of instructions up
// to I that formed it and are no longer needed.
unsigned AssemblyEmitter::fold_symbol_address(const machine::Function& function, std::vector<machine::Instruction>& code,
                             std::size_t i, const std::vector<bool>& removed,
                             const std::vector<native::LiveSet>& after,
                             const std::unordered_set<std::uint32_t>& repeated_stores) const {
    const auto& address = code[i];
    if ((address.opcode != Opcode::RelocMovl && address.opcode != Opcode::RelocLeaq) || address.may_load ||
        address.patch || address.defs.empty()) return 0;
    const auto* symbol = std::get_if<machine::SymbolOperand>(&address.operands.front());
    const auto base = register_unit(function, address.defs.front());
    if (!symbol || !base) return 0;
    const auto kind = static_cast<AddressRelocation>(symbol->relocation.value);
    const auto same = [&](machine::Register reg) { return register_unit(function, reg) == *base; };
    // The thread pointer was loaded into the same register just before.
    const bool thread = thread_relative(*symbol) && i && !removed[i - 1] && !code[i - 1].patch &&
        code[i - 1].opcode == Opcode::SegmentMovq && same(code[i - 1].defs.front()) &&
        std::ranges::all_of(address.uses, same);
    if (!thread && (!address.uses.empty() ||
                    (kind != AddressRelocation::Absolute && kind != AddressRelocation::Rip))) return 0;
    // A long displacement makes each access three or four bytes longer,
    // or five relative to FS, which saves 16 bytes.
    const std::size_t limit = optimizing_for_size(options_) && !thread ? 1 : 3;
    std::vector<std::pair<std::size_t, machine::Instruction>> readers;
    for (auto j = i + 1; after[j - 1].contains(*base); ++j) {
        if (j == code.size()) return 0;
        if (removed[j]) continue;
        const auto& op = code[j];
        if (std::ranges::any_of(op.uses, same)) {
            if (op.opcode == Opcode::IntrinsicNoop && std::ranges::all_of(op.defs, same)) continue;
            auto named = op;
            if (readers.size() == limit ||
                !name_base_symbol(function, named, *base, *symbol, absolute_indexed_address(processor(), options_)))
                return 0;
            // Folding a symbol into a store saves a byte but makes
            // every exit storing a different address end differently.
            if (named.opcode == Opcode::SimdMovq && named.may_store && named.operands.size() == 2 &&
                std::holds_alternative<machine::SymbolOperand>(named.operands[0])) {
                const auto* dest = std::get_if<machine::SymbolOperand>(&named.operands[1]);
                if (dest && dest->object && repeated_stores.contains(dest->object->value)) return 0;
            }
            readers.emplace_back(j, std::move(named));
            // The access may leave its result in the register.
            if (std::ranges::any_of(op.defs, same)) break;
        } else if (std::ranges::any_of(op.defs, same) || std::ranges::any_of(op.clobbers, same)) {
            return 0;
        }
    }
    if (readers.empty()) return 0;
    for (auto& [at, op] : readers) code[at] = std::move(op);
    return thread ? 2 : 1;
}

// A floating constant in a register that only stores of the block read
// becomes their immediate.
bool AssemblyEmitter::fold_stored_constant(const machine::Function& function, std::vector<machine::Instruction>& code,
                          std::size_t i, const std::vector<bool>& removed,
                          const std::vector<native::LiveSet>& after) const {
    using O = Opcode;
    const auto& def = code[i];
    if (def.patch || def.has_side_effects || def.defs.empty() || def.operands.size() < 2) return false;
    const auto reg = register_unit(function, def.defs.front());
    if (!reg) return false;
    const auto same = [&](machine::Register other) { return register_unit(function, other) == *reg; };
    std::uint64_t bits = 0;
    const bool zero = def.opcode == O::SimdXorps || def.opcode == O::SimdXorpd ||
        def.opcode == O::SimdVxorps || def.opcode == O::SimdVxorpd;
    if (zero) {
        if (!def.uses.empty() || !std::ranges::all_of(def.operands, [&](const auto& operand) {
                const auto* input = std::get_if<machine::RegisterOperand>(&operand);
                return input && same(input->value);
            })) return false;
    } else if (def.opcode == O::SimdLiteralLoadSs || def.opcode == O::SimdLiteralLoadSd) {
        const auto* pool = std::get_if<machine::LiteralPoolOperand>(&def.operands.front());
        if (!pool || pool->addend || pool->relocation.value) return false;
        bits = pool->value.value;
    } else return false;
    const std::size_t limit = !zero ? 2 : optimizing_for_size(options_) ? 1 : 4;
    std::vector<std::pair<std::size_t, O>> stores;
    for (auto j = i + 1; after[j - 1].contains(*reg); ++j) {
        if (j == code.size()) return false;
        if (removed[j]) continue;
        const auto& op = code[j];
        if (std::ranges::any_of(op.uses, same)) {
            const auto* data = op.operands.empty() ? nullptr : std::get_if<machine::RegisterOperand>(&op.operands[0]);
            if (!op.may_store || op.may_load || op.patch || !data || !same(data->value) || stores.size() == limit ||
                std::ranges::count_if(op.uses, same) != 1) return false;
            const bool single = op.opcode == O::SimdMovss || op.opcode == O::ScalarVmovss ||
                op.opcode == O::ScalarIndexedMovss;
            const bool indexed = op.opcode == O::ScalarIndexedMovss || op.opcode == O::ScalarIndexedMovsd;
            if (!single && op.opcode != O::SimdMovsd && op.opcode != O::ScalarVmovsd &&
                op.opcode != O::ScalarIndexedMovsd) return false;
            // MOVQ sign-extends a dword.
            if (!single && !std::in_range<std::int32_t>(static_cast<std::int64_t>(bits))) return false;
            stores.emplace_back(j, indexed ? (single ? O::ScalarIndexedMovl : O::ScalarIndexedMovq)
                                           : (single ? O::SimdMovl : O::SimdMovq));
        } else if (std::ranges::any_of(op.defs, same) || std::ranges::any_of(op.clobbers, same)) {
            return false;
        }
    }
    if (stores.empty()) return false;
    for (const auto& [at, opcode] : stores) {
        auto& op = code[at];
        const bool wide = opcode == O::SimdMovq || opcode == O::ScalarIndexedMovq;
        op.opcode = opcode;
        op.operands.front() = immediate_operand(bits, 0, wide ? machine::i64 : machine::i32, wide);
        std::erase_if(op.uses, same);
    }
    return true;
}

bool AssemblyEmitter::memory_compare(const IntegerLoad& input, const machine::Instruction& load,
                           machine::Instruction& cmp, machine::TargetOpcodeId reader) {
    if (cmp.operands.size() != 2 || cmp.may_load || cmp.may_store || cmp.patch ||
        cmp.has_side_effects) return false;
    const auto* rhs = std::get_if<machine::RegisterOperand>(&cmp.operands[1]);
    if (!rhs || rhs->value.kind != machine::RegisterKind::Physical || rhs->value.id != input.result)
        return false;
    const auto bits = rhs->value.mode.bits;
    const bool test = cmp.opcode == SimdSelection::compare_form(bits, true);
    if (!test && cmp.opcode != SimdSelection::compare_form(bits, false)) return false;
    auto& left = cmp.operands.front();
    const bool self = test && left == cmp.operands[1];
    const auto* imm = std::get_if<machine::ImmediateOperand>(&left);
    if (bits != input.bits) {
        if (bits < input.bits || input.bits > 32 ||
            (input.sign_extended && bits > load.defs.front().mode.bits)) return false;
        if (test && imm) {
            if (imm->value >= (1ULL << (input.bits - 1))) return false;
        } else {
            // Both extensions preserve unsigned order. Only sign
            // extension also preserves signed order at the wider width.
            using O = Opcode;
            const bool ordered = reader == O::FlagsSlt || reader == O::FlagsSle ||
                reader == O::FlagsSgt || reader == O::FlagsSge;
            if (!(ordered && input.sign_extended) && reader != O::FlagsEq && reader != O::FlagsNe &&
                reader != O::FlagsUlt && reader != O::FlagsUle && reader != O::FlagsUgt &&
                reader != O::FlagsUge) return false;
            if (!self) {
                if (!imm || test) return false;
                const auto mask = (1ULL << input.bits) - 1;
                const auto low = imm->value & mask;
                const auto extended = input.sign_extended && low > mask / 2 ? low | ~mask : low;
                if (bits < 64 ? static_cast<std::uint32_t>(extended) != static_cast<std::uint32_t>(imm->value)
                              : extended != imm->value) return false;
                left = immediate_operand(low, 0, machine::i64);
                cmp.opcode = SimdSelection::compare_form(input.bits, false);
            }
        }
    }
    if (self) {
        left = immediate_operand(0, 0, machine::i64);
        cmp.opcode = SimdSelection::compare_form(input.bits, false);
    } else if (test) {
        cmp.opcode = SimdSelection::compare_form(input.bits, true);
    }
    std::vector<machine::Register> uses;
    if (const auto* source = std::get_if<machine::RegisterOperand>(&left)) {
        if (source->value.kind != machine::RegisterKind::Physical ||
            source->value.id == input.result) return false;
        uses.push_back(source->value);
    } else if (!std::holds_alternative<machine::ImmediateOperand>(left)) return false;
    cmp.uses = std::move(uses);
    cmp.operands.pop_back();
    input.address.append(cmp);
    cmp.may_load = true;
    cmp.may_trap = load.may_trap;
    cmp.memory = load.memory;
    return true;
}

// A scheduled load can cross independent work, but neither a memory
// barrier nor a change of either component of its address.
std::optional<std::size_t> AssemblyEmitter::preceding_load(const machine::Function& function,
                                                 std::span<const machine::Instruction> code,
                                                 const std::vector<bool>& removed, std::size_t end,
                                                 std::size_t result, bool* at_load) {
    const auto same = [&](auto reg) { return register_unit(function, reg) == result; };
    for (auto i = end; i-- && end - i <= 12;) {
        if (removed[i]) continue;
        const auto& op = code[i];
        if (op.kind != machine::InstructionKind::Target || op.may_store || op.has_side_effects ||
            op.is_volatile_access || op.patch || op.frame_effect || std::ranges::any_of(op.clobbers, same)) break;
        if (std::ranges::any_of(op.defs, same)) {
            if (!op.may_load) break;
            const auto input = integer_load(function, op);
            if (!input || input->result != result) break;
            for (auto k = i + 1; k < end; ++k) {
                if (removed[k]) continue;
                for (const auto* writes : {&code[k].defs, &code[k].clobbers})
                    for (const auto reg : *writes)
                        if (const auto id = register_unit(function, reg); id && input->address.uses(*id)) {
                            if (!at_load) return {};
                            *at_load = true;
                        }
            }
            return i;
        }
        if (op.may_trap || std::ranges::any_of(op.uses, same)) break;
    }
    return {};
}

std::optional<std::size_t> AssemblyEmitter::fold_integer_compare(const machine::Function& function,
                                                std::span<machine::Instruction> code, std::size_t i,
                                                const std::vector<bool>& removed,
                                                const std::vector<native::LiveSet>& after) const {
    auto& cmp = code[i];
    if (cmp.operands.size() != 2 || cmp.may_load || cmp.may_store || cmp.patch || cmp.has_side_effects) return {};
    const auto* right = std::get_if<machine::RegisterOperand>(&cmp.operands[1]);
    if (!right || right->value.kind != machine::RegisterKind::Physical) return {};
    const auto bits = right->value.mode.bits;
    if (bits != 8 && bits != 16 && bits != 32 && bits != 64) return {};
    const bool test = cmp.opcode == SimdSelection::compare_form(bits, true);
    if (!test && cmp.opcode != SimdSelection::compare_form(bits, false)) return {};
    // A constant for a conditional move can reuse the base. In
    // that case leave the read in place and start the flags earlier.
    bool early = false;
    const auto find = [&](std::size_t reg) -> std::optional<std::size_t> {
        early = false;
        const auto at = preceding_load(function, code, removed, i, reg, &early);
        if (!at) return {};
        if (!early) {
            // A scheduled indexed read can overlap the arithmetic
            // between it and the compare. Avoid delaying both users
            // when the flags feed multiple conditional moves.
            if (*at + 1 < i && i + 1 < code.size() && after[i + 1].contains(flags_storage.value) &&
                reads_unit(function, code[i + 1], flags_storage.value) && !optimizing_for_size(options_) &&
                integer_load(function, code[*at])->address.index) return {};
            return at;
        }
        if (after[*at].contains(flags_storage.value)) return {};
        for (auto k = *at + 1; k < i; ++k) {
            if (removed[k]) continue;
            const auto& op = code[k];
            if (!integer_move_form(op.opcode) || op.may_load || !op.clobbers.empty()) return {};
            for (const auto def : op.defs)
                if (const auto id = register_unit(function, def);
                    id && (*id == flags_storage.value || reads_unit(function, cmp, *id))) return {};
        }
        return at;
    };
    const auto folded = [&](std::size_t at) {
        if (!early) return at;
        std::swap(code[at], cmp);
        return i;
    };
    if (!after[i].contains(right->value.id)) {
        const auto at = find(right->value.id);
        const auto reader = i + 1 < code.size() && !after[i + 1].contains(flags_storage.value)
            ? code[i + 1].condition_predicate : machine::TargetOpcodeId{};
        if (at && memory_compare(*integer_load(function, code[*at]), code[*at], cmp, reader)) return folded(*at);
    }
    // CMP can take the memory on either side. Keep the order for
    // relational predicates. TEST takes the memory last.
    const auto* left = std::get_if<machine::RegisterOperand>(&cmp.operands[0]);
    if (!left || left->value.kind != machine::RegisterKind::Physical || left->value.id == right->value.id ||
        after[i].contains(left->value.id)) return {};
    const auto at = find(left->value.id);
    if (!at) return {};
    const auto input = integer_load(function, code[*at]);
    if (input->bits != bits) return {};
    const auto other = right->value;
    cmp.uses = {other};
    cmp.operands.clear();
    if (test) cmp.operands.push_back(register_operand(other));
    input->address.append(cmp);
    if (!test) cmp.operands.push_back(register_operand(other));
    cmp.may_load = true;
    cmp.may_trap = code[*at].may_trap;
    cmp.memory = code[*at].memory;
    return folded(*at);
}

bool AssemblyEmitter::symbol_store(const machine::Instruction& op) {
    using O = Opcode;
    return (op.opcode == O::SimdMovb || op.opcode == O::SimdMovw || op.opcode == O::SimdMovl ||
            op.opcode == O::SimdMovq) && op.may_store && !op.may_load && op.operands.size() == 2 &&
        op.uses.size() == 1 && std::holds_alternative<machine::RegisterOperand>(op.operands[0]) &&
        std::holds_alternative<machine::SymbolOperand>(op.operands[1]);
}

// Only a destructive ALU operation can update the same bytes. A
// promotion and truncation cancel for low-bit operations. Right shifts
// additionally need the correct extension of the input.
bool AssemblyEmitter::memory_update(const machine::Function& function, machine::Instruction& store,
                   const machine::Instruction& alu, const std::optional<IntegerLoad>& input,
                   bool flags_live, const native::LiveSet& after) const {
    using O = Opcode;
    const bool indexed = store.opcode == O::ScalarIndexedStore;
    const bool symbolic = !indexed && store.opcode != O::ScalarPointerStore;
    if (store.is_volatile_access || store.patch || alu.is_volatile_access ||
        alu.patch || alu.has_side_effects || alu.may_store || (alu.may_trap && !alu.may_load) ||
        alu.defs.empty() || alu.operands.empty()) return false;
    const auto address = symbolic ? std::optional{IntegerAddress{store.operands.back()}}
                                  : integer_address(function, store, indexed);
    const auto result = register_unit(function, store.uses.back());
    if (!address || !result || address->uses(*result) ||
        register_unit(function, alu.defs.front()) != result) return false;
    const auto bits = store.uses.back().mode.bits;
    const auto width = alu.defs.front().mode.bits;
    if (width > 64 || (bits != 8 && bits != 16 && bits != 32 && bits != 64)) return false;
    if (bits > width) {
        // A dword AND clears the high half of the register. A qword
        // memory AND can do the same with a nonnegative imm32.
        const auto* mask = std::get_if<machine::ImmediateOperand>(&alu.operands.front());
        if (bits != 64 || width != 32 || alu.opcode != O::SimdAndl || !mask ||
            !std::in_range<std::int32_t>(mask->value)) return false;
    }
    const auto dest = machine::Register::physical_register({static_cast<unsigned>(*result)}, alu.defs.front().mode);
    O form = O::Invalid;
    std::optional<machine::Operand> source;
    const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
    const auto shift = alu.opcode == O::Shl || alu.opcode == O::ShrU || alu.opcode == O::ShrS;
    if (std::ranges::any_of(alu.clobbers, [&](auto reg) { return !shift || reg != flags; })) return false;
    const bool produces_flags = shift || std::ranges::find(alu.defs, flags) != alu.defs.end();
    if (alu.may_load) {
        // The other input is already in the destructive register.
        // Reversing a folded subtract would reverse the operands.
        if (symbolic || bits != width || alu.operands.size() != (indexed ? 5U : 3U) ||
            alu.operands.front() != register_operand(dest)) return false;
        const auto frame = std::get<machine::FrameAddressOperand>(address->operand);
        if (alu.operands[1] != register_operand(frame.base) ||
            pointer_displacement(alu, indexed ? 4 : 2) != frame.offset ||
            (indexed && (alu.operands[2] != register_operand(*address->index) ||
                         std::get<machine::ImmediateOperand>(alu.operands[3]).value != address->scale))) return false;
        const auto operation = alu.opcode == O::ScalarFoldedAdd ? O::Add :
            alu.opcode == O::ScalarFoldedAnd ? O::And : alu.opcode == O::ScalarFoldedOr ? O::Or :
            alu.opcode == O::ScalarFoldedXor ? O::Xor : O::Invalid;
        if (operation == O::Invalid || (!indexed && !optimizing_for_size(options_))) return false;
        form = SimdSelection::alu_form(operation, bits);
        source = register_operand(dest);
    } else {
        if (!input || input->bits != bits || input->address != *address || alu.operands.size() > 2 ||
            (width != bits && flags_live)) return false;
        if (shift) {
            if (alu.ties.empty() || alu.operands.size() != 2 || alu.operands.front() != register_operand(dest) ||
                alu.operands[1] != register_operand(fixed_gpr("rcx", machine::i8))) return false;
        } else if (alu.operands.back() != register_operand(dest)) return false;
        // The load may be the nondestructive input. In that case both
        // its register and the sum must die, and the old destination
        // must still hold the other input.
        const bool reverse = input->result != dest.id;
        if (reverse) {
            const auto* src = std::get_if<machine::RegisterOperand>(&alu.operands.front());
            if ((!indexed && !optimizing_for_size(options_)) || alu.operands.size() != 2 ||
                !src || register_unit(function, src->value) != input->result ||
                after.contains(input->result) || address->uses(input->result)) return false;
        }
        for (const auto operation : {O::Add, O::Sub, O::And, O::Or, O::Xor, O::Neg, O::Not,
                                     O::Shl, O::ShrS, O::ShrU}) {
            if (shift ? alu.opcode != operation : alu.opcode != SimdSelection::alu_form(operation, width)) continue;
            if (reverse && operation != O::Add && operation != O::Or &&
                operation != O::And && operation != O::Xor) return false;
            auto narrow = operation;
            if (width > bits && operation == O::ShrS && !input->sign_extended) {
                // Integer promotion makes the arithmetic shift of a
                // zero-extended byte or word a logical shift in memory.
                if (bits != 32 && !input->zero_extended) return false;
                narrow = O::ShrU;
            }
            if (width > bits && operation == O::ShrU && input->sign_extended) return false;
            if (operation == O::Shl || operation == O::ShrU || operation == O::ShrS) {
                if (!indexed && !optimizing_for_size(options_)) return false;
                // A qword shift masks the count to six bits. Every
                // narrower form ignores bit five, including shifts by 32.
                if (width == 64 && bits != width) {
                    const auto* count = std::get_if<machine::ImmediateOperand>(&alu.operands.front());
                    if (!count || (count->value & 32)) return false;
                }
            }
            form = SimdSelection::alu_form(narrow, bits);
        }
        if (alu.opcode == SimdSelection::step_form(width, true))
            form = SimdSelection::step_form(bits, true);
        if (alu.opcode == SimdSelection::step_form(width, false))
            form = SimdSelection::step_form(bits, false);
        if (form == O::Invalid) return false;
        if (reverse) {
            auto reg = dest;
            reg.mode = machine::IntegerMode(bits);
            source = register_operand(reg);
        } else if (alu.operands.size() == 2) {
            source = alu.operands[shift ? 1 : 0];
            if (auto* reg = std::get_if<machine::RegisterOperand>(&*source)) {
                if (reg->value.kind != machine::RegisterKind::Physical || reg->value.id == dest.id) return false;
                if (reg->value.mode.bits == width) reg->value.mode = machine::IntegerMode(bits);
            } else if (auto* imm = std::get_if<machine::ImmediateOperand>(&*source)) {
                if (bits < width) imm->value &= (1ULL << bits) - 1;
            } else return false;
        }
    }
    store.opcode = form;
    store.operands.clear();
    store.uses.clear();
    if (source) {
        store.operands.push_back(*source);
        if (const auto* reg = std::get_if<machine::RegisterOperand>(&*source))
            store.uses.push_back(reg->value);
    }
    address->append(store);
    if (produces_flags) store.defs = {flags};
    if (std::ranges::find(alu.uses, flags) != alu.uses.end()) store.uses.push_back(flags);
    store.may_load = true;
    store.may_trap |= alu.may_trap;
    store.register_reservations.clear();
    return true;
}

void AssemblyEmitter::shorten_integer_form(const machine::Function& function, machine::Instruction& op,
                          bool flags_live) const {
    using O = Opcode;
    using I = Instruction;
    if (op.patch || op.frame_effect || op.has_side_effects || op.defs.empty() ||
        op.defs.front().kind != machine::RegisterKind::Physical || op.operands.empty()) return;
    const auto dest = op.defs.front();
    const bool wide = dest.mode == machine::i64;
    const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
    if (op.opcode == O::SimdMovl || op.opcode == O::SimdMovq) {
        if (flags_live || !optimizing_for_size(options_) || op.operands.size() != 2) return;
        auto* imm = std::get_if<machine::ImmediateOperand>(&op.operands.front());
        if (!imm || imm->value != (wide ? UINT64_MAX : UINT32_MAX)) return;
        imm->value = UINT64_MAX;
        imm->is_signed = true;
        op.opcode = wide ? O::SimdOrq : O::SimdOrl;
        op.defs.push_back(flags);
        return;
    }
    if (op.opcode == O::FrameLea || op.opcode == O::ScalarLeal) {
        machine::FrameAddressOperand address;
        if (const auto* frame = std::get_if<machine::FrameAddressOperand>(&op.operands.front())) {
            address = *frame;
        } else if (const auto* slot = std::get_if<machine::StackSlotOperand>(&op.operands.front());
                   slot && function.frame.program && function.frame.program->addresses) {
            address = local_address(*function.frame.program, slot_offset(function, slot->slot) + slot->offset);
        } else return;
        if (address.offset != 0) return;
        auto from = address.base;
        from.mode = dest.mode;
        op.opcode = wide ? O::SimdMovq : O::SimdMovl;
        op.operands.front() = register_operand(from);
        op.uses = {from};
        op.may_load = false;
        return;
    }
    if (flags_live || (op.opcode != O::ScalarIndexedPointer &&
        op.opcode != O::ScalarLeaqIndexed && op.opcode != O::ScalarLealIndexed) ||
        op.operands.size() != 5 || std::get<machine::ImmediateOperand>(op.operands[2]).value != 1 ||
        std::get<machine::ImmediateOperand>(op.operands[3]).value) return;
    const auto base = std::get<machine::RegisterOperand>(op.operands[0]).value;
    const auto index = std::get<machine::RegisterOperand>(op.operands[1]).value;
    if (base.id != dest.id && index.id != dest.id) return;
    const auto add = wide ? I::Addq : I::Addl;
    const auto lea = wide ? I::Leaq : I::Leal;
    if (!optimizing_for_size(options_) &&
        (processor().latency(add) > processor().latency(lea) ||
         processor().instruction_cost(add).issue > processor().instruction_cost(lea).issue)) return;
    auto other = base.id == dest.id ? index : base;
    other.mode = dest.mode;
    op.opcode = wide ? O::SimdAddq : O::SimdAddl;
    op.operands = {register_operand(other), register_operand(dest)};
    op.uses = {dest, other};
    op.ties = {{0, 0}};
    op.defs.push_back(flags);
}

// A SETcc produces exactly zero or one. What tests that byte can read
// its flags instead if nothing in between writes them. Returns the place
// of the test or branch that then no longer reads the byte.
std::optional<std::size_t> AssemblyEmitter::forward_condition(const machine::Function& function, const machine::Block& block,
                                                   std::size_t first, std::span<machine::Instruction> code,
                                                   const std::vector<bool>& removed,
                                                   const std::vector<native::LiveSet>& after) {
    using O = Opcode;
    using K = machine::InstructionKind;
    const auto& set = code[first];
    if (set.opcode != O::ScalarSetcc || set.patch || set.defs.empty() ||
        set.condition_predicate.empty()) return std::nullopt;
    const auto reg = set.defs.front();
    const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
    const auto writes = [&](const machine::Instruction& op) {
        const auto same = [&](auto r) { return register_unit(function, r) == reg.id; };
        return std::ranges::any_of(op.defs, same) || std::ranges::any_of(op.clobbers, same);
    };
    // MOV can form a zero without the flags that XOR writes.
    machine::Instruction* zero = nullptr;
    auto at = first + 1;
    for (; at < code.size(); ++at) {
        auto& op = code[at];
        if (removed[at]) continue;
        if (op.kind == K::ConditionalBranch || op.opcode == O::SimdTestb) break;
        if (op.patch || writes(op) || (zero && std::ranges::find(op.uses, flags) != op.uses.end())) return std::nullopt;
        if (flag_effect(op) == native::FlagEffect::Preserve) continue;
        if (zero || op.opcode != O::SimdXorl || op.operands.size() != 2 || op.operands[0] != op.operands[1])
            return std::nullopt;
        zero = &op;
    }
    if (at == code.size() || code[at].patch) return std::nullopt;
    auto& test = code[at];
    const auto keep_flags = [&] {
        if (!zero) return;
        zero->opcode = O::SimdMovl;
        zero->operands[0] = immediate_operand(0, 0, machine::i32);
        zero->defs.resize(1);
        zero->uses.clear();
        zero->ties.clear();
        zero->clobbers.clear();
    };
    if (test.kind == K::ConditionalBranch) {
        if (!test.condition_predicate.empty() || test.uses.size() != 1 || test.uses.front().mode != machine::i8 ||
            register_unit(function, test.uses.front()) != reg.id ||
            std::ranges::any_of(block.edge_programs, [](const auto& edge) { return !edge.target; })) return std::nullopt;
        test.operands.front() = register_operand(flags);
        test.uses = {flags};
        test.condition_predicate = set.condition_predicate;
        keep_flags();
        return at;
    }
    if (test.operands.size() != 2 || test.operands[0] != register_operand(reg) ||
        test.operands[1] != test.operands[0]) return std::nullopt;
    std::vector<machine::Instruction*> readers;
    for (auto i = at; after[i].contains(flags_storage.value);) {
        if (++i == code.size()) return std::nullopt;
        auto& op = code[i];
        if (removed[i]) continue;
        if (std::ranges::find(op.uses, flags) != op.uses.end()) {
            if ((op.opcode != O::ScalarSetcc && op.opcode != O::ScalarCmovl && op.opcode != O::ScalarCmovq &&
                 op.kind != K::ConditionalBranch) || op.patch ||
                (op.condition_predicate != O::FlagsEq && op.condition_predicate != O::FlagsNe)) return std::nullopt;
            readers.push_back(&op);
        }
        if (std::ranges::find(op.defs, flags) != op.defs.end()) break;
    }
    for (auto* reader : readers)
        reader->condition_predicate = reader->condition_predicate == O::FlagsNe
            ? set.condition_predicate : machine_opcode(inverse_flags(set.condition_predicate));
    keep_flags();
    return at;
}

// A signed-byte push sign-extends to the word popped. A call
// reading just a dword argument and clobbering its whole register
// cannot observe the difference from MOVL's zero extension.
void AssemblyEmitter::shorten_call_constant(const machine::Function& function, machine::Instruction& op,
                           const machine::Instruction& call) const {
    if (call.kind != machine::InstructionKind::Call || call.patch || op.opcode != Opcode::SimdMovl ||
        op.patch || op.operands.size() != 2 || op.defs.size() != 1 || !op.uses.empty()) return;
    auto* imm = std::get_if<machine::ImmediateOperand>(&op.operands.front());
    auto* out = std::get_if<machine::RegisterOperand>(&op.operands.back());
    if (!imm || !out || imm->value < UINT32_MAX - 127 || imm->value > UINT32_MAX ||
        out->value.kind != machine::RegisterKind::Physical || out->value.mode != machine::i32 ||
        op.defs.front() != out->value || std::ranges::find(call.uses, out->value) == call.uses.end() ||
        std::ranges::any_of(call.uses, [&](auto reg) {
            return reg.mode.bits > 32 && same_storage(function, out->value, reg);
        })) return;
    const auto result = machine::Register::physical_register({out->value.id}, machine::i64);
    if (std::ranges::find(call.clobbers, result) == call.clobbers.end()) return;
    auto copy = op;
    copy.opcode = Opcode::SimdMovq;
    copy.defs.front() = result;
    copy.operands.back() = register_operand(result);
    copy.operands.front() = immediate_operand(static_cast<std::uint64_t>(
        static_cast<std::int32_t>(imm->value)), 0, machine::i64, true);
    if (stack_move_bytes(function, copy)) op = std::move(copy);
}

// XCHG with the accumulator saves the ModRM byte. It destroys
// the source, so require a last use and an unpreserved register.
void AssemblyEmitter::compact_accumulator_copy(const machine::Function& function, machine::Instruction& op,
                              const native::LiveSet& after) const {
    const bool wide = op.opcode == Opcode::SimdMovq;
    if ((!wide && op.opcode != Opcode::SimdMovl) || op.patch || op.has_side_effects ||
        op.may_load || op.may_store || op.frame_effect || !op.clobbers.empty() ||
        !op.register_reservations.empty() || op.operands.size() != 2 ||
        op.defs.empty() || op.uses.size() != 1) return;
    const auto* from = std::get_if<machine::RegisterOperand>(&op.operands.front());
    const auto* to = std::get_if<machine::RegisterOperand>(&op.operands.back());
    if (!from || !to) return;
    const auto* src = selected_view(function, from->value);
    const auto* dst = selected_view(function, to->value);
    if (!src || !dst || src->register_class != RegisterClass::integer ||
        dst->register_class != RegisterClass::integer || src->storage_id == dst->storage_id ||
        src->storage_name == "rsp" || dst->storage_name == "rsp" ||
        (src->encoding_number && dst->encoding_number) || after.contains(src->storage_id) ||
        !same_storage(function, from->value, op.uses.front()) ||
        !std::ranges::all_of(op.defs, [&](auto def) { return same_storage(function, to->value, def); }) ||
        (wide && stack_move_bytes(function, op) == 2) ||
        !boundary_may_clobber(hir_, dynamic_plans_, function.source, *canonical_storage_view({src->storage_id})) ||
        register_reserved(processor().target(), options_, *abi_model(function.abi), src->storage_name))
        return;
    op.opcode = wide ? Opcode::ScalarXchgq : Opcode::ScalarXchgl;
    op.clobbers.push_back(machine::Register::physical_register({src->storage_id}, machine::i64));
}

// An instruction at TO that reads REG in place of what FROM made of it
// keeps the register live in between, which the next fold must know.
void AssemblyEmitter::extend_life(std::vector<native::LiveSet>& after, std::size_t from, std::size_t to,
                        machine::Register reg) {
    for (; from < to; ++from) after[from].insert(reg.id);
}

// Selection may have reduced two displacements to one by turning a
// load and store into an update. Reconsider a single remaining use.
bool AssemblyEmitter::fold_address_sum(const machine::Function& function, std::span<machine::Instruction> code,
                             std::size_t i, const std::vector<bool>& removed,
                             std::vector<native::LiveSet>& after) {
    using O = Opcode;
    const auto& sum = code[i];
    if (sum.defs.empty() || sum.patch || sum.frame_effect || sum.has_side_effects ||
        sum.may_load || sum.may_store || !sum.clobbers.empty()) return false;
    const auto dest = sum.defs.front();
    if (dest.kind != machine::RegisterKind::Physical || dest.mode != machine::i64) return false;
    auto base = dest;
    std::optional<machine::Register> index;
    unsigned scale = 1;
    std::int64_t offset{};
    if (sum.opcode == O::SimdAddq && sum.operands.size() == 2 &&
        sum.operands.back() == register_operand(dest)) {
        const auto* imm = std::get_if<machine::ImmediateOperand>(&sum.operands.front());
        if (!imm) return false;
        offset = static_cast<std::int64_t>(imm->value);
    } else if (sum.opcode == O::FrameLea && sum.operands.size() == 2) {
        const auto* address = std::get_if<machine::FrameAddressOperand>(&sum.operands.front());
        if (!address) return false;
        base = address->base;
        offset = address->offset;
    } else if ((sum.opcode == O::ScalarLeaqIndexed || sum.opcode == O::ScalarIndexedPointer) &&
               sum.operands.size() == 5 && std::holds_alternative<machine::RegisterOperand>(sum.operands[0])) {
        base = std::get<machine::RegisterOperand>(sum.operands[0]).value;
        index = std::get<machine::RegisterOperand>(sum.operands[1]).value;
        scale = static_cast<unsigned>(std::get<machine::ImmediateOperand>(sum.operands[2]).value);
        offset = static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(sum.operands[3]).value);
    } else return false;
    if (!std::in_range<std::int32_t>(offset)) return false;
    const auto same = [&](auto reg) { return register_unit(function, reg) == dest.id; };
    for (auto k = i + 1; k < code.size() && k - i <= 12; ++k) {
        if (removed[k]) continue;
        auto& op = code[k];
        if (op.kind != machine::InstructionKind::Target || op.patch || op.frame_effect) return false;
        const auto use = std::ranges::find_if(op.uses, same);
        if (use == op.uses.end()) {
            if (sum.opcode == O::SimdAddq && reads_unit(function, op, flags_storage.value)) return false;
            for (const auto* writes : {&op.defs, &op.clobbers})
                for (const auto reg : *writes)
                    if (const auto id = register_unit(function, reg);
                        id && (*id == dest.id || *id == base.id || (index && *id == index->id))) return false;
            continue;
        }
        if (sum.opcode == O::SimdAddq && after[i].contains(flags_storage.value)) {
            // INC and DEC preserve carry, which can die at the update.
            if (after[k].contains(flags_storage.value) || !op.may_store ||
                !reads_unit(function, op, flags_storage.value)) return false;
            bool step = false;
            for (unsigned bits : {8U, 16U, 32U, 64U})
                step |= op.opcode == SimdSelection::step_form(bits, true) ||
                        op.opcode == SimdSelection::step_form(bits, false);
            if (!step) return false;
        }
        if ((!op.may_load && !op.may_store) || std::ranges::count_if(op.uses, same) != 1 ||
            (after[k].contains(dest.id) && !std::ranges::any_of(op.defs, same))) return false;
        const bool indexed = op.opcode == O::ScalarIndexedLoad || op.opcode == O::ScalarIndexedStore;
        if (indexed || op.opcode == O::ScalarPointerLoad || op.opcode == O::ScalarPointerStore) {
            if (use != op.uses.begin() || (indexed && index) || !integer_address(function, op, indexed)) return false;
            const auto slot = op.uses.size() + indexed;
            offset += pointer_displacement(op, slot);
            if (!std::in_range<std::int32_t>(offset)) return false;
            op.operands.resize(slot);
            op.operands[0] = register_operand(base);
            op.uses[0] = base;
            if (index) {
                op.opcode = op.may_load ? O::ScalarIndexedLoad : O::ScalarIndexedStore;
                op.uses.insert(op.uses.begin() + 1, *index);
                op.operands.insert(op.operands.begin() + 1, register_operand(*index));
                op.operands.push_back(immediate_operand(scale, 0, machine::i64));
            }
            op.operands.push_back(immediate_operand(static_cast<std::uint64_t>(offset), 0, machine::i64, true));
            extend_life(after, i, k, base);
            if (index) extend_life(after, i, k, *index);
            return true;
        }
        if (index && (op.operands.size() != 2 || !op.may_load || op.may_store ||
                      (!extension_form(op.opcode) && !integer_move_form(op.opcode)))) return false;
        for (auto& operand : op.operands) {
            auto* address = std::get_if<machine::FrameAddressOperand>(&operand);
            if (!address || address->base != dest) continue;
            offset += address->offset;
            if (!std::in_range<std::int32_t>(offset)) return false;
            *address = {base, static_cast<std::int32_t>(offset)};
            *use = base;
            if (index) {
                op.uses.push_back(*index);
                op.operands.insert(op.operands.begin() + 1,
                                   {register_operand(*index), immediate_operand(scale, 0, machine::i64)});
            }
            extend_life(after, i, k, base);
            if (index) extend_life(after, i, k, *index);
            return true;
        }
        return false;
    }
    return false;
}

// A copy introduced by allocation can separate the two-address
// operation from its real source. LEA has an independent destination.
bool AssemblyEmitter::copy_to_lea(machine::Instruction& op, machine::Register from, machine::Register to) const {
    using O = Opcode;
    using I = Instruction;
    if (op.defs.empty() || op.defs.front() != to || op.operands.empty() ||
        op.operands.back() != register_operand(to) || op.may_load || op.may_store ||
        op.patch || op.has_side_effects || op.frame_effect || !op.clobbers.empty()) return false;
    const auto bits = to.mode.bits;
    const bool wide = bits == 64;
    if ((!wide && bits != 32) || from.mode != to.mode) return false;
    const auto lea = wide ? I::Leaq : I::Leal;
    const auto move = wide ? I::Movq : I::Movl;
    const auto shift = op.opcode == SimdSelection::alu_form(O::Shl, bits);
    const auto alu = shift ? (wide ? I::Shlq : I::Shll) : (wide ? I::Addq : I::Addl);
    if (!processor().has_instruction(lea) || (!optimizing_for_size(options_) &&
        (processor().latency(lea) > processor().latency(alu) + processor().latency(move) ||
         processor().instruction_cost(lea).issue >= processor().instruction_cost(alu).issue +
                                                  processor().instruction_cost(move).issue))) return false;
    const auto* literal = std::get_if<machine::ImmediateOperand>(&op.operands.front());
    from.mode = machine::i64;
    if (shift) {
        if (!literal || literal->value < 1 || literal->value > 3 || from.id == fixed_gpr("rsp", machine::i64).id)
            return false;
        // Without a base the encoding has a compulsory disp32.
        const bool twice = literal->value == 1;
        if (!twice && optimizing_for_size(options_)) return false;
        const auto scale = twice ? 1U : 1U << literal->value;
        op.opcode = wide ? O::ScalarLeaqIndexed : O::ScalarLealIndexed;
        op.operands = {twice ? register_operand(from) : immediate_operand(0, 0, machine::i64),
                       register_operand(from), immediate_operand(scale, 0, machine::i64),
                       immediate_operand(0, 0, machine::i64), register_operand(to)};
        op.uses = {from};
        if (twice) op.uses.push_back(from);
    } else {
        std::int64_t offset;
        if (op.opcode == SimdSelection::step_form(bits, true)) offset = 1;
        else if (op.opcode == SimdSelection::step_form(bits, false)) offset = -1;
        else {
            const bool sub = op.opcode == SimdSelection::alu_form(O::Sub, bits);
            if (!literal || (!sub && op.opcode != SimdSelection::alu_form(O::Add, bits))) return false;
            offset = wide ? static_cast<std::int64_t>(literal->value) : static_cast<std::int32_t>(literal->value);
            if (!std::in_range<std::int32_t>(offset)) return false;
            if (sub) offset = -offset;
            if (!std::in_range<std::int32_t>(offset)) return false;
        }
        op.opcode = wide ? O::FrameLea : O::ScalarLeal;
        op.operands = {machine::FrameAddressOperand{from, static_cast<std::int32_t>(offset)}, register_operand(to)};
        op.uses = {from};
    }
    op.ties.clear();
    std::erase(op.defs, machine::Register::physical_register(flags_storage, machine::i64));
    return true;
}

// A compare, test or extending move can read a narrow part of
// the original register. Do not change any address or tied use.
bool AssemblyEmitter::forward_low_copy(const machine::Function& function, machine::Instruction& op,
                             machine::Register from, machine::Register to, const native::LiveSet& after) {
    const auto same = [&](auto reg) { return register_unit(function, reg) == to.id; };
    if (op.patch || op.frame_effect || !op.ties.empty() ||
        (after.contains(to.id) && !std::ranges::any_of(op.defs, same))) return false;
    // A folded memory update reads its register operand once.
    // Forward a full-width copy only when no address uses it.
    if (op.may_store) {
        if (!op.may_load || op.is_volatile_access ||
            (op.opcode != Opcode::SimdAddq && op.opcode != Opcode::SimdSubq) ||
            from.mode != machine::i64 || to.mode != machine::i64 ||
            op.uses.empty() || op.uses.front() != to || op.operands.empty() ||
            op.operands.front() != register_operand(to) ||
            std::ranges::count_if(op.uses, same) != 1) return false;
        op.uses.front() = from;
        op.operands.front() = register_operand(from);
        return true;
    }
    if (op.has_side_effects) return false;
    const bool extend = extension_form(op.opcode);
    const auto bits = to.mode.bits;
    const auto compare = [&](unsigned width) {
        return op.opcode == SimdSelection::compare_form(width, false) ||
               op.opcode == SimdSelection::compare_form(width, true);
    };
    if (!extend && !compare(8) && !compare(16) && !compare(32) && !compare(64)) return false;
    auto count = std::ranges::count_if(op.uses, same);
    if (!count) return false;
    for (const auto& operand : op.operands) {
        if (extend && &operand != &op.operands.front()) break;
        const auto* reg = std::get_if<machine::RegisterOperand>(&operand);
        if (reg && same(reg->value)) {
            if (reg->value.mode.bits > bits || reg->value.mode.bits > from.mode.bits) return false;
            --count;
        }
    }
    if (count || std::ranges::any_of(op.uses, [&](auto reg) {
            return same(reg) && reg.kind != machine::RegisterKind::Physical;
        })) return false;
    for (auto& operand : op.operands) {
        if (extend && &operand != &op.operands.front()) break;
        if (auto* reg = std::get_if<machine::RegisterOperand>(&operand); reg && same(reg->value))
            reg->value.id = from.id;
    }
    for (auto& use : op.uses) if (same(use)) use.id = from.id;
    return true;
}

bool AssemblyEmitter::fold_integer_copy(const machine::Function& function, std::span<machine::Instruction> code,
                       std::size_t i, const std::vector<bool>& removed,
                       std::vector<native::LiveSet>& after) const {
    const auto& copy = code[i];
    if ((!integer_move_form(copy.opcode) && !extension_form(copy.opcode)) ||
        copy.uses.size() != 1 || copy.defs.empty() || copy.operands.size() != 2 ||
        copy.patch || copy.frame_effect || copy.has_side_effects || !copy.clobbers.empty() ||
        copy.may_load || copy.may_store) return false;
    const auto src = copy.uses.front();
    const auto dst = copy.defs.front();
    const auto integer = [](auto reg) {
        const auto* view = reg.kind == machine::RegisterKind::Physical ? canonical_storage_view({reg.id}) : nullptr;
        return view && view->register_class == RegisterClass::integer && view->storage_name != "rsp";
    };
    if (!integer(src) || !integer(dst) || copy.operands[0] != register_operand(src) ||
        copy.operands[1] != register_operand(dst)) return false;
    // Do not extend a reserved argument's lifetime past its capture.
    if (!copy.abi_copy_endpoints.empty() && register_reserved(processor().target(), options_,
            *abi_model(function.abi), canonical_storage_view({src.id})->storage_name)) return false;
    for (auto j = i + 1; j < code.size() && j <= i + 8; ++j) {
        if (removed[j]) continue;
        auto& op = code[j];
        if (op.kind != machine::InstructionKind::Target || op.patch || op.frame_effect) return false;
        if (reads_unit(function, op, dst.id)) {
            if ((after[j].contains(flags_storage.value) || !copy_to_lea(op, src, dst)) &&
                (!options_.cprop_registers || !forward_low_copy(function, op, src, dst, after[j]))) return false;
            extend_life(after, i, j, src);
            return true;
        }
        for (const auto* writes : {&op.defs, &op.clobbers})
            for (const auto reg : *writes)
                if (const auto id = register_unit(function, reg); id && (*id == src.id || *id == dst.id))
                    return false;
    }
    return false;
}

// A word-sized intersection followed only by a low-bit test need
// not preserve the high half of its physical destination.
void AssemblyEmitter::widen_tested_word(const machine::Function& function, std::span<machine::Instruction> code,
                              std::size_t i, const std::vector<bool>& removed,
                              const std::vector<native::LiveSet>& after) {
    auto& op = code[i];
    if (op.opcode != Opcode::SimdAndw || op.patch || op.may_load || op.may_store || op.has_side_effects ||
        op.uses.size() != 2 || op.defs.empty() || op.operands.size() != 2 ||
        after[i].contains(flags_storage.value)) return;
    const auto dest = op.defs.front();
    if (dest.kind != machine::RegisterKind::Physical || op.operands.back() != register_operand(dest) ||
        op.operands.front() != register_operand(op.uses.front()) || op.uses.back() != dest) return;
    for (auto k = i + 1; k < code.size() && k <= i + 8; ++k) {
        if (removed[k]) continue;
        const auto& test = code[k];
        if (test.kind != machine::InstructionKind::Target || test.patch || test.frame_effect) return;
        if (!reads_unit(function, test, dest.id)) {
            if (!integer_move_form(test.opcode) || test.defs.empty() ||
                register_unit(function, test.defs.front()) == dest.id) return;
            continue;
        }
        if ((test.opcode != Opcode::SimdTestb && test.opcode != Opcode::SimdTestw) ||
            after[k].contains(dest.id) || test.may_load || test.may_store) return;
        op.opcode = Opcode::SimdAndl;
        op.defs.front().mode = machine::i32;
        for (auto& use : op.uses) use.mode = machine::i32;
        for (auto& arg : op.operands) std::get<machine::RegisterOperand>(arg).value.mode = machine::i32;
        return;
    }
}

void AssemblyEmitter::compact_integer_forms(machine::Function& function) const {
    if (!options_.peephole2 && !options_.fold_memory_operands) return;
    const auto live = native::unit_liveness(function, flags_storage.value + 1, phi_instruction, true);
    const auto unit = [&](auto reg) { return register_unit(function, reg); };
    std::vector<bool> dropped(function.virtual_registers.size());
    native::DenseSet lost(flags_storage.value + 1);
    std::unordered_set<std::uint32_t> repeated_stores;
    if (options_.crossjumping && options_.fold_memory_operands && options_.combine_addresses &&
        optimizing_for_size(options_) && function.blocks.size() > 1) {
        std::unordered_set<std::uint32_t> stores;
        for (const auto& block : function.blocks) for (const auto& op : block.instructions) {
            if (!symbol_store(op) || op.opcode != Opcode::SimdMovq) continue;
            const auto object = std::get<machine::SymbolOperand>(op.operands.back()).object;
            if (object && !stores.insert(object->value).second) repeated_stores.insert(object->value);
        }
    }
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        if (code.empty()) continue;
        auto out = live.blocks[live.index(block.id)].out;
        for (const auto& program : block.edge_programs) {
            // Staging registers that the copies set first are not inputs.
            native::DenseSet set(flags_storage.value + 1);
            for (const auto& op : program.instructions) {
                for (const auto reg : op.uses)
                    if (const auto id = unit(reg); id && !set.contains(*id)) out.insert(*id);
                for (const auto reg : op.defs)
                    if (const auto id = unit(reg)) set.insert(*id);
            }
        }
        auto current = out;
        const auto read = [&](auto reg) { if (const auto id = unit(reg)) current.insert(*id); };
        std::vector<native::LiveSet> after(code.size());
        std::vector<bool> removed(code.size());
        const auto walk = [&] {
            current = out;
            for (auto i = code.size(); i-- > 0;) {
                const auto& op = code[i];
                after[i] = current;
                if (removed[i]) continue;
                for (const auto* writes : {&op.defs, &op.clobbers})
                    for (const auto reg : *writes)
                        if (const auto id = unit(reg)) current.erase(*id);
                for (const auto reg : op.uses) read(reg);
                for (const auto reg : op.live_across_call) read(reg);
            }
        };
        walk();
        const auto discard = [&](std::size_t i) {
            removed[i] = true;
            for (const auto def : code[i].defs) {
                if (def.kind == machine::RegisterKind::Virtual) dropped[def.id] = true;
                if (const auto id = unit(def)) lost.insert(*id);
            }
            if (code[i].debug_definition) dropped[code[i].debug_definition->value] = true;
        };
        for (std::size_t i = 0; i < code.size(); ++i) {
            if (removed[i]) continue;
            auto& op = code[i];
            const auto tested = options_.peephole2 && options_.compare_branch_fusion
                ? forward_condition(function, block, i, code, removed, after) : std::nullopt;
            if (tested) {
                // Another reader of the byte still needs SETcc. It leaves
                // the original flags intact, so either way omit TEST.
                const auto unit_of = op.defs.front().id;
                const auto reads_byte = [&](const machine::Instruction& step) {
                    return std::ranges::any_of(step.uses, [&](auto reg) { return unit(reg) == unit_of; });
                };
                if (code[*tested].opcode == Opcode::SimdTestb) discard(*tested);
                bool needed = after[*tested].contains(unit_of);
                for (auto j = i + 1; j < *tested; ++j) needed |= !removed[j] && reads_byte(code[j]);
                if (!needed) discard(i);
                // What stood between them keeps the flags.
                for (auto j = i; j <= *tested; ++j) after[j].insert(flags_storage.value);
                continue;
            }
            const bool flags_live = after[i].contains(flags_storage.value);
            if (options_.peephole2) shorten_integer_form(function, op, flags_live);
            if (!options_.fold_memory_operands || i == 0 || removed[i - 1]) continue;
            if (((op.opcode == Opcode::ScalarPointerStore || op.opcode == Opcode::ScalarIndexedStore) &&
                 !op.uses.empty()) || symbol_store(op)) {
                const auto result = unit(op.uses.back());
                if (!result || after[i].contains(*result)) continue;
                auto j = i - 1;
                const auto same = [&](auto reg) { return unit(reg) == result; };
                const auto low_bits = [&](const machine::Instruction& step) {
                    const auto bits = op.uses.back().mode.bits;
                    return (step.opcode == Opcode::IntrinsicNoop ||
                            (step.opcode == Opcode::FrameMovzbl && bits == 8) ||
                            (step.opcode == Opcode::SimdMovzwl && bits <= 16)) &&
                        !step.patch && !step.may_load && !step.may_store && !step.has_side_effects &&
                        step.uses.size() == 1 && same(step.uses.front()) && step.clobbers.empty() &&
                        std::ranges::all_of(step.defs, same);
                };
                while (j && !removed[j] && low_bits(code[j])) --j;
                if (removed[j]) continue;
                // A word update may also feed a carry into a different
                // register. Keep the update at the low arithmetic, so
                // the high word still consumes exactly those flags.
                auto carry = j;
                while (carry && !removed[carry] && code[carry].opcode == Opcode::IntrinsicNoop &&
                       code[carry].uses.size() == 1 && code[carry].defs.size() == 1 &&
                       !code[carry].patch && code[carry].clobbers.empty() &&
                       same_storage(function, code[carry].uses[0], code[carry].defs[0]))
                    --carry;
                const auto& high = code[carry];
                const bool chain = carry && !removed[carry] && !removed[carry - 1] &&
                    op.uses.back().mode.bits == 64 &&
                    !high.patch && !high.has_side_effects &&
                    !high.may_load && !high.may_store && !high.may_trap &&
                    (high.opcode == Opcode::SimdAdcq || high.opcode == Opcode::SimdSbbq) &&
                    (code[carry - 1].opcode == Opcode::SimdAddq || code[carry - 1].opcode == Opcode::SimdSubq) &&
                    high.clobbers.empty() && std::ranges::none_of(high.uses, same) &&
                    std::ranges::none_of(high.defs, [&](auto written) {
                        return std::ranges::any_of(op.uses, [&](auto input) { return unit(input) == unit(written); });
                    });
                if (chain) j = carry - 1;
                std::optional<std::size_t> at;
                if (!code[j].may_load) {
                    at = preceding_load(function, code, removed, j, *result);
                    if (!at && code[j].operands.size() == 2) {
                        const auto* reg = std::get_if<machine::RegisterOperand>(&code[j].operands.front());
                        if (const auto src = reg ? unit(reg->value) : std::nullopt; src && src != result)
                            at = preceding_load(function, code, removed, j, *src);
                    }
                }
                auto input = at ? integer_load(function, code[*at]) : std::nullopt;
                bool copied = false;
                if (chain && !input && j && !removed[j - 1]) {
                    // A fixed destination may have captured the loaded
                    // word. Both that copy and its input must die here.
                    const auto& copy = code[j - 1];
                    if (integer_move_form(copy.opcode) && copy.uses.size() == 1 && copy.defs.size() == 1 &&
                        same(copy.defs[0]) && copy.uses[0].mode == machine::i64 &&
                        copy.defs[0].mode == machine::i64 && copy.clobbers.empty() &&
                        !copy.patch && !copy.frame_effect && !copy.has_side_effects &&
                        !copy.may_load && !copy.may_store && !copy.may_trap) {
                        if (const auto src = unit(copy.uses[0]); src && !after[j - 1].contains(*src)) {
                            at = preceding_load(function, code, removed, j - 1, *src);
                            if (at) {
                                input = integer_load(function, code[*at]);
                                input->result = *result;
                                copied = true;
                            }
                        }
                    }
                }
                if (memory_update(function, op, code[j], input, flags_live || chain, after[chain ? j : i])) {
                    if (at) {
                        op.may_trap |= code[*at].may_trap;
                        discard(*at);
                    }
                    if (chain) {
                        if (copied) discard(j - 1);
                        std::swap(code[j], op);
                        discard(i);
                        for (auto mark = carry + 1; mark < i; ++mark)
                            if (low_bits(code[mark])) discard(mark);
                    } else {
                        for (; j < i; ++j) discard(j);
                    }
                } else if (options_.peephole2 && !op.patch &&
                           (op.uses.back().mode.bits == 8 || op.uses.back().mode.bits == 16) &&
                           std::ranges::none_of(std::span(op.uses).first(op.uses.size() - 1), same)) {
                    // A dead register need not be extended before storing
                    // its low bits, even for a different destination.
                    for (auto k = j + 1; k < i; ++k) discard(k);
                }
            } else if (const auto compared = fold_integer_compare(function, code, i, removed, after)) {
                discard(*compared);
            } else if (const auto load = fold_loaded_operand(function, code, i, removed, after[i])) {
                discard(*load);
            } else if (tests_equality(code, i)) {
                std::swap(op.operands[0], op.operands[1]);
                if (const auto other = fold_loaded_operand(function, code, i, removed, after[i])) discard(*other);
                else std::swap(op.operands[0], op.operands[1]);
            }
        }
        if (options_.fold_memory_operands) {
            walk();
            if (options_.combine_addresses) {
                bool changed = false;
                for (auto i = code.size(); i-- > 0;)
                    if (!removed[i] && fold_address_sum(function, code, i, removed, after)) {
                        discard(i);
                        changed = true;
                    }
                if (changed) walk();
            }
            for (std::size_t i = 0; i < code.size(); ++i) {
                if (removed[i]) continue;
                auto unneeded = options_.combine_addresses ? fold_symbol_address(
                    function, code, i, removed, after, repeated_stores) : 0U;
                if (!unneeded && fold_stored_constant(function, code, i, removed, after)) unneeded = 1;
                while (unneeded) discard(i - --unneeded);
            }
        }
        if (options_.peephole2 && !hir_.function(function.source).naked) {
            walk();
            for (auto i = code.size(); i-- > 0;)
                if (!removed[i] && fold_integer_copy(function, code, i, removed, after)) discard(i);
            walk();
            for (std::size_t i = 0; i < code.size(); ++i)
                if (!removed[i]) widen_tested_word(function, code, i, removed, after);
        }
        if (options_.peephole2 && optimizing_for_size(options_) && !hir_.function(function.source).naked) {
            walk();
            for (std::size_t i = 0; i < code.size(); ++i)
                if (!removed[i]) {
                    if (i + 1 < code.size() && !removed[i + 1])
                        shorten_call_constant(function, code[i], code[i + 1]);
                    compact_accumulator_copy(function, code[i], after[i]);
                }
        }
        std::size_t index = 0;
        std::erase_if(code, [&](const auto&) { return removed[index++]; });
    }
    // PHIs and coalesced projections are names, not new writes. A
    // deleted physical definition must not reappear under those names
    // on another incoming path, including a loop backedge.
    if (!function.debug_states.empty()) {
        for (const auto& block : function.blocks)
            for (const auto& op : block.instructions)
                if (phi_instruction(op) || op.opcode == Opcode::IntrinsicNoop)
                    for (const auto def : op.defs)
                        if (def.kind == machine::RegisterKind::Virtual)
                            if (const auto id = unit(def); id && lost.contains(*id)) dropped[def.id] = true;
        native::discard_debug_values(function, dropped);
    }
}

void AssemblyEmitter::fold_byte_reversing_accesses(machine::Function& function) {
    const auto swapped_move = [](const machine::Instruction& access, bool load, unsigned bits)
        -> std::optional<Opcode> {
        if (access.may_load != load || access.may_store == load) return {};
        const auto op = access.opcode;
        if (op == Opcode::ScalarPointerLoad) return Opcode::ScalarPointerLoadBE;
        if (op == Opcode::ScalarPointerStore) return Opcode::ScalarPointerStoreBE;
        if (op == Opcode::ScalarIndexedLoad) return Opcode::ScalarIndexedLoadBE;
        if (op == Opcode::ScalarIndexedStore) return Opcode::ScalarIndexedStoreBE;
        if (op == Opcode::SimdMovl && bits == 32) return Opcode::ScalarMovbel;
        if (op == Opcode::SimdMovq && bits == 64) return Opcode::ScalarMovbeq;
        return {};
    };
    const auto swap = [](const machine::Instruction& inst) {
        return (inst.opcode == Opcode::ScalarBswapl || inst.opcode == Opcode::ScalarBswapq) &&
            !inst.defs.empty() && inst.uses.size() == 1;
    };
    if (std::ranges::none_of(function.blocks, [&](const auto& block) {
            return std::ranges::any_of(block.instructions, swap);
        })) return;
    const auto live = native::unit_liveness(function, flags_storage.value + 1, phi_instruction, true);
    const auto unit = [&](machine::Register reg) { return register_unit(function, reg); };
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        std::vector<std::optional<Opcode>> replacements(code.size());
        std::vector<bool> removed(code.size());
        struct FoldedLoad {
            std::size_t load, swap;
            machine::Register input;
        };
        std::vector<FoldedLoad> folded_loads;
        const auto same_register = [&](auto left, auto right) {
            const auto storage = unit(left);
            return left.mode == right.mode && storage && storage == unit(right);
        };
        native::walk_liveness(block, live.blocks[live.index(block.id)], unit, phi_instruction,
            [&](std::size_t i, const native::LiveSet&, const native::LiveSet& after) {
                if (!i || removed[i]) return;
                const auto& inst = code[i];
                const auto& prev = code[i - 1];
                if (swap(prev) && !replacements[i]) {
                    const auto reg = prev.defs.front();
                    const auto opcode = swapped_move(inst, false, reg.mode.bits);
                    // The store's address must still be formed from the
                    // same registers, even if one also holds the data.
                    const auto data = inst.opcode == Opcode::ScalarPointerStore ? 1U :
                        inst.opcode == Opcode::ScalarIndexedStore ? 2U : 0U;
                    if (opcode && data < inst.operands.size() && !after.contains(reg.id) &&
                        std::ranges::count_if(inst.uses, [&](auto use) { return unit(use) == reg.id; }) == 1) {
                        const auto input = std::get_if<machine::RegisterOperand>(&inst.operands[data]);
                        if (input && same_register(input->value, reg)) {
                            auto& store = code[i];
                            for (auto& use : store.uses)
                                if (same_register(use, reg)) use = reg;
                            store.operands[data] = register_operand(reg);
                            replacements[i] = opcode;
                            removed[i - 1] = true;
                        }
                    }
                }
                if (!swap(inst) || removed[i]) return;
                const auto output = inst.defs.front();
                auto input = output;
                auto load = i - 1;
                if (i > 1 && (prev.opcode == Opcode::SimdMovl || prev.opcode == Opcode::SimdMovq) &&
                    !prev.may_load && !prev.defs.empty() && same_register(prev.defs.front(), output) &&
                    prev.uses.size() == 1 && prev.uses.front().mode == output.mode) {
                    input = prev.uses.front();
                    --load;
                }
                const auto opcode = swapped_move(code[load], true, output.mode.bits);
                const auto input_unit = unit(input);
                if (opcode && input_unit && !code[load].defs.empty() &&
                    same_register(code[load].defs.front(), input) &&
                    (same_register(input, output) || !after.contains(*input_unit))) {
                    const auto storage = machine::Register::physical_register(
                        {static_cast<std::uint32_t>(*input_unit)}, input.mode);
                    folded_loads.push_back({load, i, storage});
                    replacements[load] = opcode;
                    removed[i] = true;
                }
            });
        const auto virtual_register = [](auto reg) {
            return reg.kind == machine::RegisterKind::Virtual;
        };
        for (const auto& [load, swapped, input] : folded_loads) {
            // The load now writes the swapped image. A source variable bound
            // to the former load result must not be described by this register.
            auto& access = code[load];
            access.defs.front() = input;
            std::erase_if(access.defs, virtual_register);
            access.debug_definition.reset();
            auto& result = code[swapped - 1];
            if (load != swapped - 1) {
                for (auto& use : result.uses)
                    if (same_register(use, input)) use = input;
                std::erase_if(result.defs, virtual_register);
            }
            for (const auto def : code[swapped].defs)
                if (virtual_register(def)) result.defs.push_back(def);
            result.debug_definition = code[swapped].debug_definition;
        }
        for (std::size_t i = 0; i < code.size(); ++i)
            if (replacements[i]) code[i].opcode = *replacements[i];
        std::size_t index = 0;
        std::erase_if(code, [&](const auto&) { return removed[index++]; });
    }
}

// On the unequal edge, CMP has already computed the unsigned order.
// SBB r,r gives -1 for the lower offset and 0 for the higher one.
void AssemblyEmitter::fold_carry_addresses(machine::Function& function) const {
    if (!function.labels.empty()) return;
    const bool use_index = processor().has_instruction(Instruction::Sbbq) &&
        processor().latency(Instruction::Sbbq) <= processor().latency(Instruction::Addq) +
            processor().latency(Instruction::Cmovneq);
    const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
    std::optional<native::MachineLiveness> live;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        if (block.id == function.entry || block.predecessors.size() != 1 ||
            code.size() < 6 || code.size() > 7 || !block.edge_programs.empty() ||
            code.back().kind != machine::InstructionKind::Branch ||
            code[0].opcode != Opcode::FrameLea ||
            (code[1].opcode != Opcode::SimdAddq && code[1].opcode != Opcode::FrameLea) ||
            (code[2].opcode != Opcode::SimdCmpl && code[2].opcode != Opcode::SimdCmpq) ||
            std::ranges::any_of(code, [](const auto& op) { return op.patch || op.frame_effect; })) continue;
        auto& pred = function.blocks[block.predecessors.front().value];
        if (pred.instructions.size() < 2 || !pred.edge_programs.empty()) continue;
        const auto& branch = pred.instructions.back();
        auto& cmp = pred.instructions[pred.instructions.size() - 2];
        if (branch.kind != machine::InstructionKind::ConditionalBranch ||
            (branch.condition_predicate != Opcode::FlagsEq && branch.condition_predicate != Opcode::FlagsNe) ||
            cmp.opcode != code[2].opcode || cmp.operands.size() != 2 || cmp.patch ||
            code[2].operands.size() != 2 || cmp.uses.size() != 2 ||
            !std::holds_alternative<machine::RegisterOperand>(cmp.operands[0]) ||
            !std::holds_alternative<machine::RegisterOperand>(cmp.operands[1])) continue;
        // Only the unequal edge may choose the operand order. The
        // opposite arm must not flip the carry a second time.
        const auto unequal = branch.condition_predicate == Opcode::FlagsNe ? 1U : 2U;
        if (std::get<machine::BlockOperand>(branch.operands[unequal]).target != block.id) continue;
        const bool swap = cmp.operands != code[2].operands;
        if (swap && (cmp.operands[0] != code[2].operands[1] ||
                     cmp.operands[1] != code[2].operands[0])) continue;

        const auto* address = std::get_if<machine::FrameAddressOperand>(&code[0].operands[0]);
        if (!address || code[0].defs.empty() || code[1].defs.empty()) continue;
        const auto base = address->base;
        const auto index = code[0].defs.front();
        const auto other = code[1].defs.front();
        if (index.kind != machine::RegisterKind::Physical || base == index || other == index ||
            std::ranges::any_of(cmp.uses, [&](auto r) { return r.id == other.id || r.id == index.id; }))
            continue;
        std::int64_t high;
        if (code[1].opcode == Opcode::FrameLea) {
            const auto* upper = std::get_if<machine::FrameAddressOperand>(&code[1].operands[0]);
            if (!upper || upper->base != base) continue;
            high = upper->offset;
        } else {
            const auto* addend = std::get_if<machine::ImmediateOperand>(&code[1].operands[0]);
            if (!addend || other != base || code[1].uses.front() != base) continue;
            high = static_cast<std::int64_t>(addend->value);
        }
        // The two-address CMOV can require a copy into its tied
        // destination when that register held a comparison input.
        const bool copied = code.size() == 7;
        const auto& select = code[copied ? 4 : 3];
        if (select.opcode != Opcode::ScalarCmovq || select.uses.size() != 3 ||
            select.defs.front() != select.uses[1]) continue;
        const bool inverted = select.condition_predicate == Opcode::FlagsUge;
        if (!inverted && select.condition_predicate != Opcode::FlagsUlt) continue;
        const auto source = inverted ? other : index;
        const auto tied = inverted ? index : other;
        if (select.uses[0] != source) continue;
        if (copied) {
            const auto& copy = code[3];
            if (copy.opcode != Opcode::SimdMovq || copy.uses.size() != 1 ||
                copy.uses.front() != tied || copy.defs.front() != select.uses[1] ||
                copy.defs.front() == source) continue;
        } else if (select.uses[1] != tied) continue;
        if (!std::in_range<std::int32_t>(high) || high <= address->offset) continue;
        const auto scale = static_cast<std::uint64_t>(high - address->offset);
        if (!processor().target().cost_model.indexed_displacement(scale, high)) continue;

        if (!live) live = native::unit_liveness(function, flags_storage.value + 1, phi_instruction, true);
        const auto& out = live->blocks[live->index(block.id)].out;
        if (out.contains(flags.id) ||
            (swap && live->blocks[live->index(pred.id)].out.contains(flags.id))) continue;
        auto& result = code[code.size() - 2];
        if (!use_index || result.opcode != Opcode::ScalarPointerLoad || result.uses.size() != 1 ||
            result.operands.size() != 1 || result.defs.size() != 1 ||
            register_unit(function, result.uses.front()) != select.defs.front().id) continue;
        const auto loaded = register_unit(function, result.defs.front());
        // Even byte and word loads write a full dword. If the load
        // reuses an address register, it is the loaded value that
        // leaves the block. The indexed read retains that definition.
        const auto address_live = [&](machine::Register reg) {
            return out.contains(reg.id) && loaded != reg.id;
        };
        if (address_live(source) || (copied && address_live(tied)) ||
            address_live(select.defs.front())) continue;

        if (swap) {
            std::swap(cmp.operands[0], cmp.operands[1]);
            std::swap(cmp.uses[0], cmp.uses[1]);
        }
        auto& mask = code[0];
        mask.opcode = Opcode::SimdSbbq;
        mask.uses = {index, index, flags};
        mask.defs = {index, flags};
        mask.operands = {register_operand(index), register_operand(index)};
        mask.ties = {{0, 1}};
        mask.debug_definition.reset();
        result.opcode = Opcode::ScalarIndexedLoad;
        result.uses = {base, index};
        result.operands = {register_operand(base), register_operand(index),
                           machine::ImmediateOperand{scale, 0, machine::i64},
                           machine::ImmediateOperand{static_cast<std::uint64_t>(high), 0, machine::i64, true}};
        code.erase(code.begin() + 1, code.end() - 2);
    }
}

} // namespace cross::x86_64
