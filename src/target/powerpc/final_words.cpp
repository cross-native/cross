// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/final_words.hpp"

#include "backend/native/variable_locations.hpp"
#include "backend/native/word_selection.hpp"
#include "backend/native/symbols.hpp"
#include "target/powerpc/frame.hpp"
#include "target/subtarget.hpp"

#include <bit>
#include <iterator>
#include <map>

namespace cross::powerpc {
namespace {

using native::register_operand;
machine::Operand imm(std::int64_t n) { return native::immediate_operand(static_cast<std::uint64_t>(n), true); }

class Words final : public native::WordSelector {
public:
    Words(machine::Function& function, const Subtarget& subtarget, bool debug, Diagnostics& diagnostics, const AbiEntry& abi)
        : WordSelector(function, target_facts(), debug, diagnostics), abi_(abi),
          flush_reservation_(subtarget.has_feature("dcbst-before-stwcx")), gqr_(float_gqr(subtarget)) {}

private:
    const AbiEntry& abi_;
    bool flush_reservation_;
    std::optional<unsigned> gqr_;
    unsigned next_label_{};
    void materialize(Register to, std::int32_t value) {
        if (fits(value)) {
            word(Opcode::Li, {to}, {}, {imm(value)});
        } else {
            word(Opcode::Lis, {to}, {}, {imm(value >> 16)});
            if (value & 65535)
                word(Opcode::Ori, {to}, {to}, {register_operand(to), imm(value & 65535)});
        }
    }

    void frame_access(Instruction& i) {
        const auto index = i.may_store ? 1U : 0U;
        const auto* at = std::get_if<machine::StackSlotOperand>(&i.operands[index]);
        if (!at) return;
        const auto& slot = function_.stack_slots[at->slot.value];
        auto base = hard(slot_base(function_, slot));
        auto offset = static_cast<std::int64_t>(*slot.frame_offset) + at->offset;
        const auto alignment = function_.frame.program->body_alignment;
        if (function_.frame.program->target_stack_effects && slot.kind != machine::StackSlotKind::IncomingArgument &&
            slot.kind != machine::StackSlotKind::OutgoingArgument) {
            const auto scratch = hard(frame_scratch(function_));
            materialize(scratch, static_cast<std::int32_t>(alignment - 1));
            word(Opcode::Add, {scratch}, {base, scratch}, {register_operand(base), register_operand(scratch)});
            word(Opcode::Rlwinm, {scratch}, {scratch},
                 {register_operand(scratch), imm(0), imm(0), imm(31 - std::countr_zero(alignment))});
            base = scratch;
        }
        if (!fits(offset)) {
            const auto scratch = hard(frame_scratch(function_));
            word(Opcode::Addis, {scratch}, {base},
                 {register_operand(base), imm(static_cast<std::int16_t>((offset + 32768) >> 16))});
            offset = static_cast<std::int16_t>(offset);
            base = scratch;
        }
        if (!fits(decode_opcode(i.opcode), offset)) {
            const auto scratch = hard(frame_scratch(function_));
            word(Opcode::Addi, {scratch}, {base}, {register_operand(base), imm(offset)});
            base = scratch;
            offset = 0;
        }
        i.uses.push_back(base);
        i.operands[index] = register_operand(base);
        i.operands.insert(i.operands.begin() + index + 1, imm(offset));
    }

    void copy(Instruction& i) override {
        i.kind = machine::InstructionKind::Target;
        if (i.defs.empty() || i.uses.empty()) {
            const bool load = !i.defs.empty();
            const auto value = load ? i.defs.front() : i.uses.front();
            i.opcode = access(load, floating(value.id), (value.mode.bits + 7) / 8);
            if (!load) i.operands.insert(i.operands.begin(), register_operand(value));
            if (value.mode.bits == pair_bits) {
                if (load) {
                    i.opcode = Opcode::PsqL;
                    i.operands.push_back(imm(0));
                    i.operands.push_back(imm(*gqr_));
                } else {
                    // psq_st flushes subnormals. Swap in place and restore
                    // the source, which may still be live after the spill.
                    i.opcode = Opcode::Stfs;
                    auto high = i;
                    std::get<machine::StackSlotOperand>(high.operands[1]).offset += 4;
                    const auto swap = [&] {
                        const auto src = register_operand(value);
                        word(Opcode::PsMerge10, {value}, {value, value}, {src, src});
                    };
                    for (auto* store : {&i, &high}) {
                        frame_access(*store);
                        auto& out = word(Opcode::Stfs, {}, {}, {});
                        out = std::move(*store);
                        swap();
                    }
                    keep_ = false;
                    return;
                }
            }
            frame_access(i);
            return;
        }
        const auto to = i.defs.front(), from = i.uses.front();
        if (to.id == from.id) {
            debug_anchor();
            keep_ = false;
            return;
        }
        i.opcode = from.id == link_register ? Opcode::Mflr : to.mode.bits == pair_bits ? Opcode::PsMr :
                   floating(to.id) ? Opcode::Fmr : Opcode::Mr;
        i.operands = {register_operand(from)};
    }

    void branch(Instruction& i, bool inverted) override {
        i.opcode = Opcode::Bc;
        if (i.uses.front() == hard(ctr)) i.clobbers = {hard(ctr)};
        if (inverted) std::get<machine::ImmediateOperand>(i.operands[0]).value ^= 4;
    }
    void trap(Instruction& i) override { i.opcode = Opcode::Trap; }
    void adjust(std::int64_t delta) {
        const auto sp = hard(stack_pointer);
        while (delta) {
            const auto step = std::clamp<std::int64_t>(delta, -32768, 32752);
            word(Opcode::Addi, {sp}, {sp}, {register_operand(sp), imm(step)});
            delta -= step;
        }
    }
    void reclaim_arguments(std::uint64_t bytes) override { adjust(-static_cast<std::int64_t>(bytes)); }
    void release_arguments(std::uint64_t bytes) override { adjust(static_cast<std::int64_t>(bytes)); }

    void allocate(const Instruction& i) {
        debug_anchor();
        keep_ = false;
        const auto get = [&](unsigned n) { return std::get<machine::ImmediateOperand>(i.operands[n]).value; };
        const auto alignment = std::max(16U, abi_.stack_alignment);
        const auto align = std::max(alignment, static_cast<unsigned>(get(2)));
        const auto outgoing = std::max(abi_.argument_stack_base, function_.frame.outgoing_argument_size);
        const auto area = (outgoing + alignment - 1) & -alignment;
        const bool rounds = align > alignment || get(3) < align;
        // No stack ends in the first page of memory.
        const bool small = get(1) && get(1) + area + (rounds ? align - 1 : 0) <= 4096;
        const auto sp = hard(stack_pointer), a = i.clobbers[2], b = i.clobbers[1];
        const auto bytes = i.uses[0];
        const auto to = i.defs[0];
        const auto reg = native::register_operand;
        const auto binary = [&](Opcode op, Register dst, Register x, Register y) {
            word(op, {dst}, {x, y}, {reg(x), reg(y)});
        };
        // Below an aligned stack pointer the distance rounds like the address.
        const bool distance = small && abi_.back_chain && align == alignment;
        const auto low = small && !abi_.back_chain && !rounds ? sp : a;
        // Trap when the allocation or the outgoing area wraps around.
        if (!small) word(Opcode::Tw, {}, {sp, bytes}, {imm(2), reg(sp), reg(bytes)});
        if (distance) word(Opcode::Neg, {a}, {bytes}, {reg(bytes)});
        else binary(Opcode::Sub, low, sp, bytes);
        if (rounds) word(Opcode::Rlwinm, {a}, {a}, {reg(a), imm(0), imm(0), imm(31 - std::countr_zero(align))});
        if (small && area) word(Opcode::Addi, {low}, {low}, {reg(low), imm(-static_cast<std::int64_t>(area))});
        else if (area) {
            materialize(b, static_cast<std::int32_t>(area));
            word(Opcode::Tw, {}, {a, b}, {imm(2), reg(a), reg(b)});
            binary(Opcode::Sub, a, a, b);
        }
        if (abi_.back_chain) {
            const auto fp = hard(frame_base(function_));
            const auto offset = static_cast<std::int64_t>(*abi_.back_chain);
            if (offset) {
                materialize(b, static_cast<std::int32_t>(offset));
                binary(Opcode::Add, a, a, b);
            }
            if (!distance) binary(Opcode::Sub, a, a, sp);
            word(Opcode::Lwz, {b}, {fp}, {reg(fp), imm(offset)}).may_load = true;
            word(Opcode::Stwux, {sp}, {b, sp, a}, {reg(b), reg(sp), reg(a)}).may_store = true;
            if (offset) word(Opcode::Addi, {sp}, {sp}, {reg(sp), imm(-offset)});
        } else if (low != sp) word(Opcode::Mr, {sp}, {a}, {reg(a)});
        if (fits(area)) word(Opcode::Addi, {to}, {sp}, {reg(sp), imm(area)});
        else {
            materialize(b, static_cast<std::int32_t>(area));
            binary(Opcode::Add, to, sp, b);
        }
    }

    void select_target(Instruction& i) override {
        const auto op = decode_opcode(i.opcode);
        switch (op) {
        case Opcode::WordCopy: {
            debug_anchor();
            keep_ = false;
            const auto to = i.uses[0], from = i.uses[1];
            auto left = std::get<machine::ImmediateOperand>(i.operands[0]).value;
            // LMW/STMW can only name a consecutive suffix ending at r31.
            std::size_t run = 0;
            for (auto it = i.defs.rbegin(); it != i.defs.rend() && it->id == 31 - run; ++it) ++run;
            for (unsigned off = 0; left; ) {
                if (left >= 2 && run >= 2) {
                    const auto count = static_cast<unsigned>(std::min<std::size_t>(left, run));
                    const auto first = i.defs.end() - count;
                    auto& load = word(Opcode::Lmw, {}, {from}, {register_operand(from), imm(off)});
                    load.may_load = true;
                    load.defs.assign(first, i.defs.end());
                    auto& store = word(Opcode::Stmw, {}, {}, {register_operand(to), imm(off)});
                    store.may_store = true;
                    store.uses.assign(first, i.defs.end());
                    store.uses.push_back(to);
                    left -= count;
                    off += 4 * count;
                } else {
                    const auto r = i.defs.front();
                    word(Opcode::Lwz, {r}, {from}, {register_operand(from), imm(off)}).may_load = true;
                    word(Opcode::Stw, {}, {r, to}, {register_operand(r), register_operand(to), imm(off)}).may_store = true;
                    --left;
                    off += 4;
                }
            }
            return;
        }
        case Opcode::Stwcx:
            // Insert after allocation so no spill can separate these words.
            if (flush_reservation_)
                word(Opcode::Dcbst, {}, {i.uses[1]}, {i.operands[1], i.operands[2]}).has_side_effects = true;
            return;
        case Opcode::CmpPair: {
            // An unequal high word already gives the final ordering.
            const auto label = imm(next_label_++);
            const bool sign = std::get<machine::ImmediateOperand>(i.operands.back()).value;
            std::size_t used = 0;
            const auto compare = [&](std::size_t at, bool ordered) {
                const bool constant = std::holds_alternative<machine::ImmediateOperand>(i.operands[at + 1]);
                const auto left = i.uses[used++];
                const auto op = constant ? (ordered ? Opcode::Cmpwi : Opcode::Cmplwi)
                                         : ordered ? Opcode::Cmpw : Opcode::Cmplw;
                if (constant) word(op, {cr()}, {left}, {i.operands[at], i.operands[at + 1]});
                else word(op, {cr()}, {left, i.uses[used++]}, {i.operands[at], i.operands[at + 1]});
            };
            compare(0, sign);
            word(Opcode::Bc, {}, {cr()}, {imm(6), label});
            compare(2, false);
            word(Opcode::LocalLabel, {}, {}, {label});
            keep_ = false;
            return;
        }
        case Opcode::GotBase: {
            const auto to = i.defs.front(), lr = hard(link_register);
            const auto reg = register_operand(to);
            word(Opcode::GetPc, {lr}, {}, {});
            word(Opcode::Mflr, {to}, {lr}, {});
            word(Opcode::GotHigh, {to}, {to}, {reg});
            word(Opcode::GotLow, {to}, {to}, {reg});
            keep_ = false;
            return;
        }
        case Opcode::InitialExec: {
            const auto to = i.defs.front();
            word(Opcode::TlsLoad, {to}, {i.uses[0]}, {i.operands[0], i.operands.back()}).may_load = true;
            word(Opcode::TlsAdd, {to}, {to, i.uses[1]}, {register_operand(to), i.operands.back()});
            keep_ = false;
            return;
        }
        case Opcode::MovImmediate:
            debug_anchor();
            materialize(i.defs[0], static_cast<std::int32_t>(std::get<machine::ImmediateOperand>(i.operands[0]).value));
            keep_ = false;
            return;
        case Opcode::StackAddress:
            i.opcode = Opcode::Addi;
            frame_access(i);
            return;
        case Opcode::ReadStackPointer:
        case Opcode::StackSave:
            i.opcode = Opcode::Mr;
            i.uses = {hard(stack_pointer)};
            i.operands = {register_operand(i.uses.front())};
            return;
        case Opcode::Rlwimi:
        case Opcode::Builtin:
            for (auto tie : i.ties) {
                const auto to = i.defs[tie.definition];
                auto& from = i.uses[tie.use];
                if (to.id != from.id) {
                    auto& move = word(Opcode::Mr, {to}, {from}, {register_operand(from)});
                    // The tied input replaces the old destination one
                    // instruction before the insert or builtin writes it.
                    if (i.debug_state) {
                        move.take_debug_place(i);
                        move.debug_continuation = false;
                        const std::span run(&i, 1);
                        native::restrict_locations(function_, {&run, 1});
                    }
                }
                from = to;
            }
            return;
        case Opcode::StackRestore:
            i.opcode = Opcode::Mr;
            i.defs = {hard(stack_pointer)};
            return;
        case Opcode::StackAllocate: allocate(i); return;
        default:
            if (op == Opcode::Lfs || op == Opcode::Lfd) i.may_load = true;
            if (memory(op)) frame_access(i);
        }
    }
};

// The prologue precedes every branch. In the body, expose each word
// before a restore or stack adjustment so relaxation sees its full size.
void epilogue_prefixes(std::vector<machine::Instruction>& instructions) {
    using F = machine::FrameOperation;
    std::vector<machine::Instruction> code;
    const auto sp = hard(stack_pointer);
    const auto reg = native::register_operand;
    for (auto& i : instructions) {
        const auto add = [&](Opcode op, machine::Register to, std::initializer_list<machine::Register> uses,
                             std::initializer_list<machine::Operand> operands) -> machine::Instruction& {
            // A frame effect often fits in its own word. Only rebuild
            // the block when the first prefix is needed.
            if (code.empty()) {
                code.reserve(instructions.size() + 2);
                code.insert(code.end(), std::make_move_iterator(instructions.data()),
                            std::make_move_iterator(&i));
            }
            auto& word = code.emplace_back();
            word.location = i.location;
            word.debug_continuation = true;
            word.has_side_effects = true;
            word.opcode = op;
            word.defs = {to};
            word.uses = uses;
            word.operands = operands;
            return word;
        };
        if (const auto& effect = i.frame_effect) {
            if (effect->operation == F::AdjustStack && !fits(effect->stack_delta) && !i.clobbers.empty()) {
                const auto tmp = i.clobbers.front();
                const auto delta = effect->stack_delta;
                add(Opcode::Lis, tmp, {}, {imm(delta >> 16)});
                if (delta & 65535) add(Opcode::Ori, tmp, {tmp}, {reg(tmp), imm(delta & 65535)});
            } else if (!effect->transfers.empty()) {
                const auto& transfer = effect->transfers.front();
                const bool lr = transfer.reg.id == link_register;
                auto base = sp;
                const auto offset = static_cast<std::int64_t>(transfer.offset);
                if (!fits(offset)) {
                    const auto scratch = i.clobbers.back();
                    const auto high = static_cast<std::int16_t>((offset + 32768) >> 16);
                    add(Opcode::Addis, scratch, {sp}, {reg(sp), imm(high)});
                    base = scratch;
                }
                if (lr)
                    add(Opcode::Lwz, i.clobbers.front(), {base}, {reg(base), imm(static_cast<std::int16_t>(offset))}).may_load = true;
            }
        }
        if (!code.empty()) code.push_back(std::move(i));
    }
    if (!code.empty()) instructions.swap(code);
}

} // namespace

void select_final_words(machine::Function& function, const Subtarget& subtarget, bool debug,
                        Diagnostics& diagnostics, const AbiEntry& abi) {
    Words(function, subtarget, debug, diagnostics, abi).run();
    for (auto& block : function.blocks) epilogue_prefixes(block.instructions);
}

bool shares_epilogues(const CompilerOptions& options) {
    return options.crossjumping && options.register_allocation && !options.function_sections &&
        options.code_model != CodeModel::Large && options.optimize_for != OptimizationGoal::Speed;
}

// Share a complete restore sequence only within the same ordinary text
// section. Each jump arrives with exactly the host's frame and unwind state.
void share_epilogues(machine::Module& module, const hir::Module& hir_module, const CompilerOptions& options) {
    if (!shares_epilogues(options)) return;
    using Key = std::vector<std::int64_t>;
    std::map<Key, hir::FunctionId> exits;
    // Leave headroom for prefixes, alignment and branch relaxation.
    std::uint64_t span = 0;
    for (const auto& f : module.functions) {
        span += options.function_alignment + 4;
        for (const auto& b : f.blocks) span += 12 * b.instructions.size();
    }
    if (span >= (1U << 25)) return;
    for (auto& f : module.functions) {
        const auto& entity = hir_module.function(f.source);
        if (entity.section || native::own_section(entity, options) || entity.weak || entity.naked ||
            (entity.definition && entity.definition->attribute("interrupt"))) continue;
        const auto& frame = *f.frame.program;
        if (!frame.stack_size || !fits(frame.stack_size) || f.frame.has_frame_pointer) continue;
        Key key{static_cast<std::int64_t>(frame.stack_size)};
        bool link = false, distant = false;
        for (const auto& i : frame.epilogue) {
            const auto& effect = *i.frame_effect;
            key.push_back(static_cast<std::int64_t>(effect.transfers.size()));
            if (!i.clobbers.empty()) key.push_back(i.clobbers.front().id);
            for (const auto& t : effect.transfers) {
                key.insert(key.end(), {t.reg.id, t.reg.mode.bits, t.offset});
                link |= t.reg.id == link_register;
                distant |= !fits(t.offset);
            }
        }
        if (!link || distant) continue;
        // The only prefix word reloads LR into the link temporary.
        const auto count = frame.epilogue.size() + 1;
        for (auto& block : f.blocks) {
            auto& code = block.instructions;
            if (code.size() <= count || code.back().opcode != Opcode::Blr ||
                !code[code.size() - 2].frame_effect) continue;
            auto first = code.end() - static_cast<std::ptrdiff_t>(count + 1);
            auto [it, inserted] = exits.try_emplace(key, f.source);
            if (inserted) {
                machine::Instruction label;
                label.opcode = Opcode::ExitLabel;
                label.location = first->location;
                label.debug_continuation = true;
                code.insert(first, std::move(label));
            } else {
                code.erase(first, code.end() - 1);
                auto& ret = code.back();
                ret.opcode = Opcode::BExit;
                ret.operands = {imm(it->second.value)};
            }
        }
    }
}

} // namespace cross::powerpc
