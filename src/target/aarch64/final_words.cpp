// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/final_words.hpp"

#include "target/aarch64/frame.hpp"

#include "middle/shrink_wrap.hpp"

#include <algorithm>
#include <iterator>

namespace cross::aarch64 {
namespace {

using machine::BlockId;
using machine::Instruction;
using machine::InstructionKind;
using machine::Operand;
using machine::Register;

machine::RegisterOperand reg(Register value) { return {value}; }
machine::ImmediateOperand imm(std::uint64_t value) { return {value, 0, machine::i64, false}; }

const Register& reg(const Instruction& value, std::size_t index) {
    return std::get<machine::RegisterOperand>(value.operands[index]).value;
}

std::uint64_t imm(const Instruction& value, std::size_t index) {
    return std::get<machine::ImmediateOperand>(value.operands[index]).value;
}

class WordSelection {
public:
    WordSelection(machine::Function& function, bool debug, Diagnostics& diagnostics, CodeModel model)
        : function_(function), debug_(debug), diagnostics_(diagnostics), model_(model) {}

    void run() {
        std::vector<machine::Block*> blocks;
        for (auto& block : function_.blocks) {
            if (block.id.value >= blocks.size()) blocks.resize(block.id.value + 1U);
            blocks[block.id.value] = &block;
        }
        const auto framed = machine::framed_blocks(function_);
        bool has_words = function_.frame.program && !function_.frame.program->prologue.empty();
        for (std::size_t index = 0; index < function_.layout.size(); ++index) {
            auto& block = *blocks[function_.layout[index].value];
            const auto next = index + 1 < function_.layout.size() &&
                blocks[function_.layout[index + 1].value]->cold == block.cold
                ? std::optional(function_.layout[index + 1]) : std::nullopt;
            framed_ = framed[block.id.value];
            select_block(block, next);
            if (function_.frame.begins_at(block.id)) {
                const auto& prologue = function_.frame.program->prologue;
                block.instructions.insert(block.instructions.begin(), prologue.begin(), prologue.end());
                for (std::size_t at = 0; at < prologue.size(); ++at) {
                    auto& word = block.instructions[at];
                    word.frame_effect->region = machine::FrameRegion::Prologue;
                    word.debug_continuation = true;
                }
            }
            has_words = has_words || std::ranges::any_of(block.instructions, emits_word);
        }
        if (!has_words && !function_.layout.empty()) {
            auto& code = blocks[function_.layout.back().value]->instructions;
            // A body with no words ends in an empty block or unreachable.
            if (code.empty()) {
                code.emplace_back();
                code.back().debug_continuation = true;
            }
            code.back().opcode = Opcode::Brk;
            code.back().operands = {imm(1000)};
        }
    }

private:
    void select_block(machine::Block& block, std::optional<BlockId> next) {
        tail_transfer_ = false;
        bool expanded = false;
        auto& code = block.instructions;
        for (std::size_t index = 0; index < code.size(); ++index) {
            auto& instruction = code[index];
            near_ = &instruction;
            keep_ = true;
            if (index + 1 == code.size() && function_.frame.ends_at(block.id))
                epilogue(instruction);
            select(instruction, block, next);
            if (!expanded && extra_.empty() && keep_) continue;
            if (!expanded && !keep_ && extra_.size() == 1) {
                instruction = std::move(extra_.front());
                extra_.clear();
                continue;
            }
            if (!expanded) {
                expanded = true;
                words_.reserve(code.size());
                words_.insert(words_.end(), std::make_move_iterator(code.begin()),
                              std::make_move_iterator(code.begin() + static_cast<std::ptrdiff_t>(index)));
            }
            words_.insert(words_.end(), std::make_move_iterator(extra_.begin()),
                          std::make_move_iterator(extra_.end()));
            extra_.clear();
            if (keep_) words_.push_back(std::move(instruction));
        }
        if (expanded) {
            code.swap(words_);
            words_.clear();
        }
    }

    void word(Opcode opcode, std::initializer_list<Register> defs,
              std::initializer_list<Register> uses, std::initializer_list<Operand> operands) {
        auto& instruction = extra_.emplace_back();
        instruction.opcode = opcode;
        instruction.location = near_->location;
        instruction.inline_site = near_->inline_site;
        instruction.debug_continuation = true;
        instruction.defs = defs;
        instruction.uses = uses;
        instruction.operands = operands;
    }

    void debug_anchor(Opcode opcode = Opcode::DebugAnchor) {
        if (!debug_) return;
        word(opcode, {}, {}, {});
        auto& anchor = extra_.back();
        anchor.debug_continuation = false;
        anchor.debug_state = near_->debug_state;
        // A sibling transfer has no returning call clobbers.
        if (opcode == Opcode::DebugExit && near_->tail_transfer) return;
        anchor.defs = near_->defs;
        anchor.clobbers = near_->clobbers;
    }

    void materialize(Register to, std::uint64_t value) {
        const unsigned bits = to.mode.bits > 32 ? 64 : 32;
        const unsigned pieces = bits / 16;
        if (bits == 32) value &= 0xffffffffU;
        unsigned zeros = 0;
        unsigned ones = 0;
        for (unsigned piece = 0; piece < pieces; ++piece) {
            const auto chunk = (value >> (16U * piece)) & 0xffffU;
            zeros += chunk == 0;
            ones += chunk == 0xffffU;
        }
        if (zeros < pieces - 1U && ones < pieces - 1U && logical_immediate(value, bits)) {
            const auto zero = gpr(zero_register, bits);
            word(Opcode::OrrImmediate, {to}, {zero}, {reg(zero), imm(value)});
            return;
        }
        const bool inverted = ones > zeros;
        const auto initial = inverted ? Opcode::Movn : Opcode::Movz;
        const auto skip = inverted ? 0xffffU : 0U;
        bool first = true;
        for (unsigned piece = 0; piece < pieces; ++piece) {
            const auto chunk = (value >> (16U * piece)) & 0xffffU;
            if (chunk == skip) continue;
            const auto shift = imm(16U * piece);
            if (first) word(initial, {to}, {}, {imm(chunk ^ skip), shift});
            else word(Opcode::Movk, {to}, {to}, {imm(chunk), shift});
            first = false;
        }
        if (first) word(initial, {to}, {}, {imm(0), imm(0)});
    }

    void move(Register to, Register from) {
        word(Opcode::Mov, {to}, {from}, {reg(from)});
    }

    void binary(Opcode opcode, Register to, Register a, Register b) {
        word(opcode, {to}, {a, b}, {reg(a), reg(b)});
    }

    void add_offset(Register to, Register base, std::int64_t offset) {
        const auto magnitude = static_cast<std::uint64_t>(offset < 0 ? -offset : offset);
        const auto opcode = offset < 0 ? Opcode::SubImmediate : Opcode::AddImmediate;
        if (magnitude == 0 && to.id != base.id) move(to, base);
        for (auto remaining = magnitude; remaining != 0;) {
            const auto part = arithmetic_immediate_part(remaining);
            word(opcode, {to}, {base}, {reg(base), imm(part)});
            base = to;
            remaining -= part;
        }
    }

    struct StackAddress {
        Register base;
        std::int64_t offset;
    };

    StackAddress address(const machine::StackSlotOperand& stack, Register scratch) {
        const auto& slot = function_.stack_slots[stack.slot.value];
        const auto at = frame_address(function_, slot);
        auto base = gpr(at.base, 64);
        if (at.mask_base) {
            word(Opcode::AndImmediate, {scratch}, {base}, {reg(base),
                 imm(0ULL - function_.frame.program->body_alignment)});
            base = scratch;
        }
        return {base, at.offset + stack.offset};
    }

    void frame_access(Instruction& instruction, unsigned bytes) {
        for (auto& operand : instruction.operands) {
            const auto* stack = std::get_if<machine::StackSlotOperand>(&operand);
            if (!stack) continue;
            auto at = address(*stack, gpr(frame_scratch, 64));
            if (bytes && !encodable_memory_offset(at.offset, bytes)) {
                const auto scratch = gpr(frame_scratch, 64);
                const auto clobber = std::ranges::find(instruction.clobbers, scratch);
                if (clobber == instruction.clobbers.end()) {
                    diagnostics_.error(instruction.location,
                                       "internal error: AArch64 far frame access has no scratch");
                    return;
                }
                debug_anchor();
                instruction.debug_continuation = true;
                instruction.clobbers.erase(clobber);
                const auto low = at.offset & 0xfff;
                const auto displacement = encodable_memory_offset(low, bytes) ? low : 0;
                add_offset(scratch, at.base, at.offset - displacement);
                at = {scratch, displacement};
            }
            instruction.uses.push_back(at.base);
            operand = machine::FrameAddressOperand{at.base, static_cast<std::int32_t>(at.offset)};
        }
    }

    void copy(Instruction& instruction) {
        instruction.kind = InstructionKind::Target;
        if (instruction.defs.empty() || instruction.uses.empty()) {
            const bool load = !instruction.defs.empty();
            const auto value = load ? instruction.defs.front() : instruction.uses.front();
            const auto bytes = scalar_access_bytes(value);
            if (load) {
                instruction.opcode = vector_register(value.id) ? Opcode::LdrScalar
                    : bytes == 1 ? Opcode::LoadU8 : bytes == 2 ? Opcode::LoadU16
                    : bytes == 4 ? Opcode::Load32 : Opcode::Load64;
            } else {
                instruction.opcode = bytes == 1 ? Opcode::Store8 : bytes == 2 ? Opcode::Store16
                    : bytes == 4 ? Opcode::Store32 : bytes == 8 ? Opcode::Store64 : Opcode::Store128;
                instruction.operands.insert(instruction.operands.begin(), reg(value));
            }
            frame_access(instruction, bytes);
            return;
        }
        const auto to = instruction.defs.front();
        const auto from = instruction.uses.front();
        if (to.id == from.id) {
            debug_anchor();
            keep_ = false;
            return;
        }
        instruction.operands = {reg(from)};
        if (to.mode.bits > 64) {
            instruction.opcode = Opcode::VectorMov;
            instruction.operands.push_back(imm(1));
        } else {
            instruction.opcode = vector_register(to.id) || vector_register(from.id) ? Opcode::Fmov : Opcode::Mov;
        }
    }

    void stack_allocate(const Instruction& instruction) {
        debug_anchor();
        keep_ = false;
        const auto trap = imm(next_vla_);
        const auto done = imm(next_vla_ + 1);
        next_vla_ += 2;
        word(Opcode::VlaStart, {}, {}, {trap});
        const auto bound = reg(instruction, 0);
        const bool sign = imm(instruction, 3) != 0;
        const auto x16 = gpr(16, 64);
        const auto x17 = gpr(17, 64);
        const auto sp = gpr(stack_pointer, 64);
        const auto to = instruction.defs.front();
        if (bound.mode.bits <= 32 && sign) word(Opcode::Sxtw, {x16}, {bound}, {reg(bound)});
        else move(gpr(16, bound.mode.bits <= 32 ? 32 : 64), bound);
        word(Opcode::CmpImmediate, {flags_register()}, {x16}, {reg(x16), imm(0)});
        word(Opcode::BCond, {}, {flags_register()},
             {imm(static_cast<unsigned>(sign ? Condition::Le : Condition::Eq)), trap});
        materialize(x17, imm(instruction, 1));
        binary(Opcode::Umulh, to, x16, x17);
        word(Opcode::Cbnz, {}, {to}, {reg(to), trap});
        binary(Opcode::Mul, x16, x16, x17);
        move(x17, sp);
        word(Opcode::Cmp, {flags_register()}, {x17, x16}, {reg(x17), reg(x16)});
        word(Opcode::BCond, {}, {flags_register()}, {imm(static_cast<unsigned>(Condition::Lo)), trap});
        binary(Opcode::Sub, x16, x17, x16);
        const auto outgoing_alignment = std::max(16U, function_.frame.outgoing_argument_alignment);
        const auto alignment = std::max<std::uint64_t>(outgoing_alignment, imm(instruction, 2));
        word(Opcode::AndImmediate, {x16}, {x16}, {reg(x16), imm(~(alignment - 1U))});
        const auto outgoing = function_.frame.outgoing_argument_size;
        const auto bottom = outgoing != 0 ? x17 : x16;
        if (outgoing != 0) {
            materialize(x17, (outgoing + outgoing_alignment - 1U) & ~(outgoing_alignment - 1U));
            word(Opcode::Cmp, {flags_register()}, {x16, x17}, {reg(x16), reg(x17)});
            word(Opcode::BCond, {}, {flags_register()}, {imm(static_cast<unsigned>(Condition::Lo)), trap});
            binary(Opcode::Sub, x17, x16, x17);
        }
        const auto loop = imm(stack_probe_label_bit | next_probe_++);
        const auto tail = imm(stack_probe_label_bit | next_probe_++);
        const auto touch_tail = imm(stack_probe_label_bit | next_probe_++);
        const auto adjust_tail = imm(stack_probe_label_bit | next_probe_++);
        const auto nzcv = flags_register();
        const auto zero = gpr(zero_register, 64);
        const auto touch = [&] {
            word(Opcode::Store64, {}, {sp}, {reg(zero), reg(sp), imm(0)});
            extra_.back().may_store = extra_.back().has_side_effects = true;
        };
        const auto step = [&](std::uint32_t bytes) {
            word(Opcode::SubImmediate, {sp}, {sp}, {reg(sp), imm(bytes)});
            touch();
            word(Opcode::SubImmediate, {to}, {to}, {reg(to), imm(bytes)});
        };
        const auto fits = [&](std::uint32_t limit, Operand target) {
            word(Opcode::CmpImmediate, {nzcv}, {to}, {reg(to), imm(limit)});
            word(Opcode::BCond, {}, {nzcv}, {imm(static_cast<unsigned>(Condition::Ls)), target});
        };
        binary(Opcode::Sub, to, sp, bottom);
        constexpr auto first_step = stack_probe_interval - stack_probe_caller_allowance;
        fits(first_step, touch_tail);
        step(first_step);
        word(Opcode::LocalLabel, {}, {}, {loop});
        fits(stack_probe_interval, tail);
        step(stack_probe_interval);
        word(Opcode::B, {}, {}, {loop});
        word(Opcode::LocalLabel, {}, {}, {tail});
        fits(stack_probe_caller_allowance, adjust_tail);
        word(Opcode::LocalLabel, {}, {}, {touch_tail});
        move(sp, bottom);
        touch();
        word(Opcode::B, {}, {}, {done});
        word(Opcode::LocalLabel, {}, {}, {adjust_tail});
        move(sp, bottom);
        word(Opcode::B, {}, {}, {done});
        word(Opcode::LocalLabel, {}, {}, {trap});
        word(Opcode::Brk, {}, {}, {imm(0)});
        word(Opcode::LocalLabel, {}, {}, {done});
        move(to, x16);
    }

    void select_condition(Instruction& instruction, machine::Block& block, std::optional<BlockId> next) {
        const bool bit = instruction.condition_predicate == Opcode::BranchBit;
        const bool zero = instruction.condition_predicate == Opcode::BranchZero;
        const unsigned test = bit ? 2 : zero ? 1 : 0;
        const auto truth = std::get<machine::BlockOperand>(instruction.operands[test + 1]);
        const auto falsity = std::get<machine::BlockOperand>(instruction.operands[test + 2]);
        const bool inverted = next == truth.target;
        const auto taken = inverted ? falsity : truth;
        const auto other = inverted ? truth : falsity;
        const auto condition = imm(instruction, test);
        if (bit || zero) {
            const bool nonzero = (condition != 0) != inverted;
            instruction.opcode = bit ? (nonzero ? Opcode::Tbnz : Opcode::Tbz)
                                     : (nonzero ? Opcode::Cbnz : Opcode::Cbz);
            instruction.operands[test] = taken;
        } else {
            instruction.opcode = Opcode::BCond;
            if (inverted) instruction.operands[0] = imm(condition ^ 1U);
            instruction.operands[1] = taken;
        }
        const auto target_index = bit || zero ? test : 1U;
        instruction.operands.resize(target_index + 1);
        instruction.condition_predicate = {};
        if (next == other.target) {
            instruction.operands.push_back(other);
            block.successors = {taken.target, other.target};
            return;
        }
        const auto location = instruction.location;
        const auto inline_site = instruction.inline_site;
        instruction.kind = InstructionKind::Target;
        extra_.push_back(std::move(instruction));
        instruction = {};
        instruction.kind = InstructionKind::ConditionalBranch;
        instruction.opcode = Opcode::B;
        instruction.location = location;
        instruction.inline_site = inline_site;
        instruction.debug_continuation = true;
        instruction.operands = {other, taken};
        block.successors = {other.target, taken.target};
    }

    void epilogue(Instruction& instruction) {
        if (!function_.frame.program) return;
        debug_anchor(Opcode::DebugExit);
        if (debug_) instruction.debug_continuation = true;
        if (!framed_) return;
        // Keep the frame template for the shared stack-state verifier.
        for (const auto& effect : function_.frame.program->epilogue) {
            auto& word = extra_.emplace_back(effect);
            word.frame_effect->region = machine::FrameRegion::Epilogue;
            word.debug_continuation = true;
        }
    }

    void vector_copy(Instruction& instruction, Register from, std::uint64_t arrangement) {
        const auto to = instruction.defs.front();
        if (to.id != from.id) {
            debug_anchor();
            word(Opcode::VectorMov, {to}, {from}, {reg(from), imm(arrangement)});
            instruction.debug_continuation = true;
        }
    }

    void absolute_address(Register to, const Operand& address) {
        word(Opcode::MovzAddress, {to}, {}, {address, imm(0)});
        for (unsigned part = 1; part < 4; ++part)
            word(Opcode::MovkAddress, {to}, {to}, {address, imm(part)});
    }

    void select_target(Instruction& instruction) {
        const auto opcode = decode_opcode(instruction.opcode);
        switch (opcode) {
        case Opcode::MovImmediate:
            debug_anchor();
            materialize(instruction.defs.front(), imm(instruction, 0));
            keep_ = false;
            return;
        case Opcode::StackAddress: {
            debug_anchor();
            const auto at = address(std::get<machine::StackSlotOperand>(instruction.operands[0]), instruction.defs.front());
            add_offset(instruction.defs.front(), at.base, at.offset);
            keep_ = false;
            return;
        }
        case Opcode::PageAddress: {
            const auto to = instruction.defs.front();
            const auto& symbol = instruction.operands.front();
            debug_anchor();
            word(Opcode::Adrp, {to}, {}, {symbol});
            word(Opcode::AddLow, {to}, {to}, {reg(to), symbol});
            keep_ = false;
            return;
        }
        case Opcode::AbsoluteAddress:
            debug_anchor();
            absolute_address(instruction.defs.front(), instruction.operands.front());
            keep_ = false;
            return;
        case Opcode::TlsDescriptor: {
            const auto x0 = gpr(0, 64), x1 = gpr(1, 64);
            const auto symbol = instruction.operands.front();
            debug_anchor();
            word(Opcode::AdrpTlsDescriptor, {x0}, {}, {symbol});
            word(Opcode::LoadTlsDescriptor, {x1}, {x0}, {symbol});
            word(Opcode::AddTlsDescriptor, {x0}, {x0}, {symbol});
            instruction.opcode = Opcode::CallTlsDescriptor;
            instruction.uses = {x0, x1};
            instruction.debug_continuation = true;
            return;
        }
        case Opcode::LoadTprel: {
            if (model_ == CodeModel::Tiny) {
                instruction.opcode = Opcode::LoadTprelLiteral;
                return;
            }
            const auto to = instruction.defs.front();
            const auto symbol = instruction.operands.front();
            debug_anchor();
            word(Opcode::AdrpTprelGot, {to}, {}, {symbol});
            instruction.opcode = Opcode::LoadTprelGot;
            instruction.uses = {to};
            instruction.operands = {reg(to), symbol};
            instruction.debug_continuation = true;
            return;
        }
        case Opcode::Builtin:
            for (const auto& tie : instruction.ties) {
                const auto to = instruction.defs[tie.definition];
                auto& from = instruction.uses[tie.use];
                if (to.id != from.id) {
                    debug_anchor();
                    word(vector_register(to.id) ? Opcode::Fmov : Opcode::Mov,
                         {to}, {from}, {reg(from)});
                    instruction.debug_continuation = true;
                }
                from = to;
            }
            return;
        case Opcode::ReadStackPointer:
        case Opcode::StackSave:
            instruction.opcode = Opcode::Mov;
            instruction.uses = {gpr(stack_pointer, 64)};
            instruction.operands = {reg(instruction.uses.front())};
            return;
        case Opcode::StackRestore:
            instruction.opcode = Opcode::Mov;
            instruction.defs = {gpr(stack_pointer, 64)};
            instruction.clobbers.clear();
            return;
        case Opcode::StackAllocate:
            stack_allocate(instruction);
            return;
        case Opcode::FmovImmediate:
            if (imm(instruction, 0) == 0) {
                const auto zero = gpr(zero_register, instruction.defs.front().mode.bits);
                instruction.opcode = Opcode::Fmov;
                instruction.operands = {reg(zero)};
                instruction.uses = {zero};
            }
            return;
        case Opcode::Bfi: {
            const auto to = instruction.defs.front();
            const auto base = reg(instruction, 0);
            if (to.id != base.id) {
                debug_anchor();
                move(to, base);
                instruction.debug_continuation = true;
            }
            instruction.uses[0] = to;
            instruction.operands[0] = reg(to);
            return;
        }
        case Opcode::VectorLoadRows:
        case Opcode::VectorLoadColumns: {
            const auto& dst = instruction.defs;
            const auto n = static_cast<unsigned>(dst.size());
            const auto base = instruction.uses.front();
            bool consecutive = true;
            for (unsigned k = 1; k < n; ++k)
                consecutive &= dst[k].id == first_vector + (dst[0].id - first_vector + k) % 32;
            if (consecutive && instruction.opcode == Opcode::VectorLoadColumns) {
                instruction.opcode = Opcode::VectorLoadStructure;
                return;
            }
            // ZIP complete rows when cheaper or allocation split the tuple.
            // The upper half of each result is dead. Use it to retain the
            // odd column until EXT, without imposing a scratch register.
            debug_anchor();
            const auto extract_pair = [&](Register to, Register from) {
                word(Opcode::VectorExt, {to}, {from, from}, {reg(from), reg(from), imm(8), imm(1)});
            };
            const auto load = [&](Opcode op, Register to, unsigned offset) {
                word(op, {to}, {base}, {reg(base), imm(offset)});
                extra_.back().may_load = true;
            };
            if (n == 3) {
                load(Opcode::Load64, dst[0], 0);
                load(Opcode::Load64, dst[1], 12);
            } else {
                word(n == 2 ? Opcode::LoadPair64 : Opcode::LoadPair128,
                     {dst[0], dst[1]}, {base}, {reg(base), imm(0)});
                extra_.back().may_load = true;
            }
            if (n == 4) {
                word(Opcode::VectorZip2, {dst[2]}, {dst[0], dst[1]}, {reg(dst[0]), reg(dst[1]), imm(5)});
                extract_pair(dst[3], dst[2]);
            }
            word(Opcode::VectorZip1, {dst[0]}, {dst[0], dst[1]}, {reg(dst[0]), reg(dst[1]), imm(5)});
            if (n == 3) {
                load(Opcode::Load32, dst[1], 20);
                load(Opcode::Load32, dst[2], 8);
                word(Opcode::VectorInsertLane, {dst[2]}, {dst[2], dst[1]},
                     {reg(dst[2]), reg(dst[1]), imm(1), imm(0), imm(32)});
            }
            extract_pair(dst[1], dst[0]);
            keep_ = false;
            return;
        }
        case Opcode::VectorLoadThreeOverlap: {
            const auto result = instruction.defs[0], base = instruction.uses[0];
            debug_anchor();
            word(Opcode::Load64, {result}, {base}, {reg(base), imm(4)});
            extra_.back().may_load = true;
            instruction.debug_continuation = true;
            instruction.opcode = Opcode::VectorLd1Lane;
            instruction.uses = {result, base};
            instruction.operands = {reg(result), reg(base), imm(64), imm(1)};
            return;
        }
        case Opcode::VectorLoadThree: {
            const auto result = instruction.defs[0], next = instruction.defs[1], base = instruction.uses[0];
            debug_anchor();
            if (next.id == base.id) {
                word(Opcode::Load64, {result, next}, {base}, {reg(base), imm(0), imm(8)});
                extra_.back().may_load = true;
            } else {
                word(Opcode::Load64, {result}, {base}, {reg(base), imm(0)});
                extra_.back().may_load = true;
                word(Opcode::AddImmediate, {next}, {base}, {reg(base), imm(8)});
            }
            instruction.debug_continuation = true;
            instruction.opcode = Opcode::VectorLd1Lane;
            instruction.defs = {result};
            instruction.uses = {result, next};
            instruction.operands = {reg(result), reg(next), imm(32), imm(2)};
            return;
        }
        case Opcode::VectorLd1Lane:
        case Opcode::VectorInsert:
        case Opcode::VectorInsertLane:
        case Opcode::VectorFmla:
        case Opcode::VectorFmls:
        case Opcode::VectorSmlal:
        case Opcode::VectorUmlal:
        case Opcode::VectorSmlsl:
        case Opcode::VectorUmlsl:
        case Opcode::VectorMla:
        case Opcode::VectorMls:
        case Opcode::VectorFmlaElement:
        case Opcode::VectorFmlsElement: {
            const auto to = instruction.defs.front();
            const auto from = reg(instruction, 0);
            vector_copy(instruction, from, to.mode.bits > 64 ? 1U : 0U);
            instruction.operands[0] = reg(to);
            std::ranges::replace(instruction.uses, from, to);
            // An input can alias the old accumulator and is still read.
            for (const auto& operand : instruction.operands) {
                if (const auto* value = std::get_if<machine::RegisterOperand>(&operand);
                    value && std::ranges::find(instruction.uses, value->value) == instruction.uses.end()) {
                    instruction.uses.push_back(value->value);
                }
            }
            return;
        }
        case Opcode::VectorSelect: {
            const auto arrangement = imm(instruction, 3);
            const auto to = instruction.defs.front();
            const auto mask = reg(instruction, 0);
            const auto truth = reg(instruction, 1);
            const auto falsity = reg(instruction, 2);
            const bool bit = to.id == falsity.id;
            const bool bif = to.id == truth.id;
            auto first = truth;
            auto second = falsity;
            instruction.opcode = Opcode::VectorBsl;
            if (to.id != mask.id) {
                if (bit || bif) {
                    instruction.opcode = bit ? Opcode::VectorBit : Opcode::VectorBif;
                    first = bit ? truth : falsity;
                    second = mask;
                } else {
                    vector_copy(instruction, mask, arrangement);
                }
            }
            instruction.uses = {to, first, second};
            instruction.operands = {reg(first), reg(second), imm(arrangement)};
            return;
        }
        case Opcode::VectorConstant:
        case Opcode::ScalarPoolConstant: {
            const auto bytes = opcode == Opcode::VectorConstant
                ? (imm(instruction, 2) != 0 ? 16U : 8U)
                : static_cast<unsigned>(imm(instruction, 2));
            const auto bits = machine::ImmediateOperand{imm(instruction, 0),
                bytes == 16 ? imm(instruction, 1) : 0, {static_cast<std::uint16_t>(8 * bytes)}, false};
            const auto kind = opcode == Opcode::VectorConstant
                ? machine::LiteralPoolKind::Vector : machine::LiteralPoolKind::Floating;
            const auto literal = machine::LiteralPoolOperand{bits, {}, 0, kind};
            const auto page = instruction.defs[1];
            debug_anchor();
            if (model_ == CodeModel::Tiny) {
                instruction.opcode = Opcode::PoolLoadLiteral;
                instruction.defs.resize(1);
                instruction.operands = {literal};
                return;
            }
            if (model_ == CodeModel::Large) {
                absolute_address(page, literal);
                instruction.opcode = bytes == 16 ? Opcode::Load128 : Opcode::Load64;
                instruction.defs.resize(1);
                instruction.uses = {page};
                instruction.operands = {reg(page), imm(0)};
                return;
            }
            word(Opcode::PoolPage, {page}, {}, {literal});
            instruction.opcode = Opcode::PoolLoad;
            instruction.defs.resize(1);
            instruction.uses = {page};
            instruction.operands = {reg(page), literal};
            instruction.debug_continuation = true;
            return;
        }
        default:
            if (instruction.may_load || instruction.may_store)
                frame_access(instruction, memory_access_bytes(opcode));
            return;
        }
    }

    void select(Instruction& instruction, machine::Block& block, std::optional<BlockId> next) {
        switch (instruction.kind) {
        case InstructionKind::Target: select_target(instruction); return;
        case InstructionKind::Copy: copy(instruction); return;
        case InstructionKind::Branch:
            if (std::get<machine::BlockOperand>(instruction.operands[0]).target != next)
                instruction.opcode = Opcode::B;
            return;
        case InstructionKind::ConditionalBranch: select_condition(instruction, block, next); return;
        case InstructionKind::IndirectBranch:
            instruction.opcode = std::holds_alternative<machine::SymbolOperand>(instruction.operands.front())
                ? Opcode::B : Opcode::Br;
            return;
        case InstructionKind::Call: {
            const bool direct = std::holds_alternative<machine::SymbolOperand>(instruction.operands.front());
            if (instruction.must_tail || instruction.tail_transfer) {
                epilogue(instruction);
                instruction.opcode = direct ? Opcode::B : Opcode::Br;
                tail_transfer_ = true;
            } else {
                instruction.opcode = direct ? Opcode::Bl : Opcode::Blr;
                if (instruction.operands.size() == 2) {
                    const auto popped = imm(instruction, 1);
                    instruction.operands.resize(1);
                    extra_.push_back(instruction);
                    const auto sp = gpr(stack_pointer, 64);
                    add_offset(sp, sp, -static_cast<std::int64_t>(popped));
                    keep_ = false;
                }
            }
            return;
        }
        case InstructionKind::Return:
            if (!tail_transfer_) {
                epilogue(instruction);
                if (!instruction.operands.empty()) {
                    const auto sp = gpr(stack_pointer, 64);
                    for (auto bytes = imm(instruction, 0); bytes;) {
                        const auto step = arithmetic_immediate_part(bytes);
                        word(Opcode::ReleaseArguments, {sp}, {sp}, {imm(step)});
                        bytes -= step;
                    }
                    instruction.operands.clear();
                }
                instruction.opcode = Opcode::Ret;
            }
            return;
        case InstructionKind::Trap:
            instruction.opcode = Opcode::Brk;
            instruction.operands = {imm(1000)};
            return;
        case InstructionKind::Unreachable: return;
        case InstructionKind::ImplicitDef:
        case InstructionKind::Scratch:
            diagnostics_.error(instruction.location, "unmaterialized allocation scratch");
            return;
        }
    }

    machine::Function& function_;
    bool debug_;
    bool framed_{};
    Diagnostics& diagnostics_;
    CodeModel model_;
    const Instruction* near_{};
    std::vector<Instruction> words_;
    std::vector<Instruction> extra_;
    std::uint64_t next_vla_{};
    std::uint64_t next_probe_{1};
    bool tail_transfer_{};
    bool keep_{};
};

} // namespace

bool emits_word(const Instruction& instruction) {
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::None:
    case Opcode::LocalLabel:
    case Opcode::VlaStart:
    case Opcode::FrameProbeBegin:
    case Opcode::FrameProbeEnd:
    case Opcode::DebugAnchor:
    case Opcode::DebugExit: return false;
    default: return true;
    }
}

bool encodable_memory_offset(std::int64_t offset, unsigned bytes) {
    return (offset >= -256 && offset <= 255) ||
           (offset >= 0 && offset % bytes == 0 && offset / bytes <= 4095);
}

unsigned scalar_access_bytes(Register value) {
    return value.mode.bits <= 8 ? 1U : value.mode.bits <= 16 ? 2U
         : value.mode.bits <= 32 ? 4U : value.mode.bits <= 64 ? 8U : 16U;
}

void select_final_words(machine::Function& function, bool debug, Diagnostics& diagnostics, CodeModel model) {
    WordSelection(function, debug, diagnostics, model).run();
}

} // namespace cross::aarch64
