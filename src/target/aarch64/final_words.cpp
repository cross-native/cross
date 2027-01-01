// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/final_words.hpp"

#include "backend/native/word_selection.hpp"
#include "target/aarch64/abi.hpp"
#include "target/aarch64/frame.hpp"

#include <algorithm>

namespace cross::aarch64 {
namespace {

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

class WordSelection final : public native::WordSelector {
public:
    WordSelection(machine::Function& function, bool debug, Diagnostics& diagnostics, CodeModel model,
                  unsigned probe_bytes, ObjectFormat format)
        : WordSelector(function, target_facts(), debug, diagnostics), model_(model), probe_bytes_(probe_bytes),
          format_(format) {}

private:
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
            auto at = address(*stack, gpr(access_scratch(function_), 64));
            if (bytes && !encodable_memory_offset(at.offset, bytes)) {
                const auto scratch = gpr(access_scratch(function_), 64);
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

    void copy(Instruction& instruction) override {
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
                instruction.operands.emplace(instruction.operands.begin(), reg(value));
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
            instruction.operands.emplace_back(imm(1));
        } else {
            instruction.opcode = vector_register(to.id) || vector_register(from.id) ? Opcode::Fmov : Opcode::Mov;
        }
    }

    void stack_allocate(const Instruction& instruction) {
        debug_anchor();
        keep_ = false;
        const auto bytes = reg(instruction, 0);
        const auto most = imm(instruction, 1);
        const auto base = instruction.clobbers[1];
        const auto temp = instruction.clobbers[2];
        const auto sp = gpr(stack_pointer, 64);
        const auto to = instruction.defs.front();
        const auto nzcv = flags_register();
        const auto zero = gpr(zero_register, 64);
        const bool hardware = !abi_model(function_.abi)->interrupt.empty();
        const auto touch = [&] {
            if (hardware) return;
            word(Opcode::Store64, {}, {sp}, {reg(zero), reg(sp), imm(0)});
            extra_.back().may_store = extra_.back().has_side_effects = true;
        };
        const auto stack_probe_interval = probe_bytes_;
        const auto stack_probe_caller_allowance = stack_probe_interval / 4;
        const auto first_step = stack_probe_interval - stack_probe_caller_allowance;
        const auto alignment = std::max<std::uint64_t>({16U, function_.frame.outgoing_argument_alignment, imm(instruction, 2)});
        // The outgoing argument area stays at sp, below the new object.
        const std::uint64_t outgoing = function_.frame.outgoing_argument_size;
        const auto offset = (outgoing + alignment - 1U) & ~(alignment - 1U);
        const auto gap = offset - outgoing;
        const bool rounds = gap || alignment > 16U || imm(instruction, 3) < alignment;
        const auto mask = imm(~(alignment - 1U));
        // No stack ends in the first pages of memory, and one or two touches
        // reach them.
        const auto rest = gap + (rounds ? alignment - 1U : 0U);
        if (most && most / 2 + rest <= first_step) {
            const auto low = rounds ? base : sp;
            binary(Opcode::Sub, low, sp, bytes);
            if (gap) word(Opcode::SubImmediate, {low}, {low}, {reg(low), imm(gap)});
            if (rounds) word(Opcode::AndImmediate, {sp}, {base}, {reg(base), mask});
            if (!hardware && most + rest > first_step) {
                word(Opcode::LsrImmediate, {temp}, {bytes}, {reg(bytes), imm(1)});
                word(Opcode::Store8, {}, {sp, temp}, {reg(zero), reg(sp), reg(temp), imm(0)});
                extra_.back().may_store = extra_.back().has_side_effects = true;
            }
            touch();
            add_offset(to, sp, static_cast<std::int64_t>(offset));
            return;
        }
        const auto trap = imm(next_vla_);
        const auto done = imm(next_vla_ + 1);
        next_vla_ += 2;
        word(Opcode::VlaStart, {}, {}, {trap});
        move(temp, sp);
        word(Opcode::Cmp, {nzcv}, {temp, bytes}, {reg(temp), reg(bytes)});
        word(Opcode::BCond, {}, {nzcv}, {imm(static_cast<unsigned>(Condition::Lo)), trap});
        binary(Opcode::Sub, base, temp, bytes);
        if (gap) {
            materialize(temp, gap);
            word(Opcode::Cmp, {nzcv}, {base, temp}, {reg(base), reg(temp)});
            word(Opcode::BCond, {}, {nzcv}, {imm(static_cast<unsigned>(Condition::Lo)), trap});
            binary(Opcode::Sub, base, base, temp);
        }
        if (rounds) word(Opcode::AndImmediate, {base}, {base}, {reg(base), mask});
        if (!hardware) {
            const auto loop = imm(stack_probe_label_bit | next_probe_++);
            const auto tail = imm(stack_probe_label_bit | next_probe_++);
            const auto touch_tail = imm(stack_probe_label_bit | next_probe_++);
            const auto adjust_tail = imm(stack_probe_label_bit | next_probe_++);
            const auto step = [&](std::uint32_t distance) {
                word(Opcode::SubImmediate, {sp}, {sp}, {reg(sp), imm(distance)});
                touch();
                word(Opcode::SubImmediate, {to}, {to}, {reg(to), imm(distance)});
            };
            const auto fits = [&](std::uint32_t limit, Operand target) {
                word(Opcode::CmpImmediate, {nzcv}, {to}, {reg(to), imm(limit)});
                word(Opcode::BCond, {}, {nzcv}, {imm(static_cast<unsigned>(Condition::Ls)), target});
            };
            binary(Opcode::Sub, to, sp, base);
            fits(first_step, touch_tail);
            step(first_step);
            word(Opcode::LocalLabel, {}, {}, {loop});
            fits(stack_probe_interval, tail);
            step(stack_probe_interval);
            word(Opcode::B, {}, {}, {loop});
            word(Opcode::LocalLabel, {}, {}, {tail});
            fits(stack_probe_caller_allowance, adjust_tail);
            word(Opcode::LocalLabel, {}, {}, {touch_tail});
            move(sp, base);
            touch();
            word(Opcode::B, {}, {}, {done});
            word(Opcode::LocalLabel, {}, {}, {adjust_tail});
        }
        move(sp, base);
        word(Opcode::B, {}, {}, {done});
        word(Opcode::LocalLabel, {}, {}, {trap});
        word(Opcode::Brk, {}, {}, {imm(0)});
        word(Opcode::LocalLabel, {}, {}, {done});
        add_offset(to, sp, static_cast<std::int64_t>(offset));
    }

    void branch(Instruction& instruction, bool inverted) override {
        auto& operands = instruction.operands;
        const auto test = imm(instruction, operands.size() - 1);
        if (instruction.condition_predicate == Opcode::BranchBit) {
            instruction.opcode = (test != 0) != inverted ? Opcode::Tbnz : Opcode::Tbz;
            operands.pop_back();
        } else if (instruction.condition_predicate == Opcode::BranchZero) {
            instruction.opcode = (test != 0) != inverted ? Opcode::Cbnz : Opcode::Cbz;
            operands.pop_back();
        } else {
            instruction.opcode = Opcode::BCond;
            if (inverted) operands[0] = imm(test ^ 1U);
        }
    }

    void trap(Instruction& instruction) override {
        instruction.opcode = Opcode::Brk;
        instruction.operands = {imm(1000)};
    }

    void reclaim_arguments(std::uint64_t bytes) override {
        const auto sp = gpr(stack_pointer, 64);
        add_offset(sp, sp, -static_cast<std::int64_t>(bytes));
    }

    void release_arguments(std::uint64_t bytes) override {
        const auto sp = gpr(stack_pointer, 64);
        while (bytes) {
            const auto step = arithmetic_immediate_part(bytes);
            word(Opcode::ReleaseArguments, {sp}, {sp}, {imm(step)});
            bytes -= step;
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

    void select_target(Instruction& instruction) override {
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
            if (format_ == ObjectFormat::MachO) {
                word(Opcode::LoadTlsDescriptor, {x0}, {x0}, {symbol});
                word(Opcode::Load64, {x1}, {x0}, {reg(x0), imm(0)});
            } else {
                word(Opcode::LoadTlsDescriptor, {x1}, {x0}, {symbol});
                word(Opcode::AddTlsDescriptor, {x0}, {x0}, {symbol});
            }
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
        case Opcode::Bfi:
        case Opcode::Bfxil: {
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
        case Opcode::VectorSadalp:
        case Opcode::VectorUadalp:
        case Opcode::VectorSqxtn2:
        case Opcode::VectorSqxtun2:
        case Opcode::VectorUqxtn2:
        case Opcode::VectorShrn2:
        case Opcode::VectorRshrn2:
        case Opcode::VectorSmlal2:
        case Opcode::VectorUmlal2:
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

    CodeModel model_;
    unsigned probe_bytes_;
    ObjectFormat format_;
    std::uint64_t next_vla_{};
    std::uint64_t next_probe_{1};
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

void select_final_words(machine::Function& function, bool debug, Diagnostics& diagnostics, CodeModel model,
                  unsigned probe_bytes, ObjectFormat format) {
    WordSelection(function, debug, diagnostics, model, probe_bytes, format).run();
}

} // namespace cross::aarch64
