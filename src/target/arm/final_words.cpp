// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/interfaces.hpp"
#include "target/arm/machine.hpp"
#include "target/subtarget.hpp"

#include "backend/native/jump_tables.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/word_selection.hpp"
#include "backend/native/variable_locations.hpp"

#include <algorithm>
#include <iterator>
#include <map>
#include <ranges>

namespace cross::arm {
namespace {

using native::register_operand;
using native::immediate_operand;
using machine::Instruction;
using machine::Register;
machine::Operand imm(std::int64_t n) { return immediate_operand(static_cast<std::uint64_t>(n), true); }

class Words final : public native::WordSelector {
public:
    Words(machine::Function& f, bool debug, Diagnostics& diagnostics, Encoding state, unsigned temp,
          bool speed, bool clz, bool single, bool compact)
        : WordSelector(f, facts(), debug, diagnostics), encoding(state), scratch(hard(temp)),
          short_divide(speed), has_clz(clz), single_only(single), small_immediates(compact) {}
    unsigned next_label{};

private:
    const Encoding encoding;
    const Register scratch;
    const bool short_divide, has_clz, single_only, small_immediates;
    void thumb_bump(Register to, std::int64_t offset) {
        while (offset > 0) {
            const auto step = std::min<std::int64_t>(offset, 255);
            word(Op::Add, {to}, {to}, {register_operand(to), imm(step)});
            offset -= step;
        }
    }
    void thumb_address(Register to, Register base, std::int64_t offset) {
        if (base.id == sp && offset >= 0 && offset <= 1020 && !(offset % 4)) {
            word(Op::Add, {to}, {base}, {register_operand(base), imm(offset)});
        } else if (offset) {
            // Literal loads and high-register ADD preserve a live carry.
            word(Op::Literal, {to}, {}, {imm(static_cast<unsigned>(offset))});
            word(Op::Add, {to}, {to, base}, {register_operand(to), register_operand(base)});
        } else word(Op::Mov, {to}, {base}, {register_operand(base)});
    }
    void add(Register to, Register base, std::int64_t delta) {
        const auto amount = static_cast<unsigned>(delta < 0 ? -delta : delta);
        if (encoding.t16) {
            if (to.id != sp) return thumb_address(to, base, delta);
            for (unsigned left = amount; left; ) {
                const auto step = std::min(left, 508U);
                word(delta < 0 ? Op::Sub : Op::Add, {to}, {base}, {register_operand(base), imm(step)});
                left -= step;
            }
            return;
        }
        if (small_immediates && amount && encoding.immediate(Op::Add, amount)) {
            word(delta < 0 ? Op::Sub : Op::Add, {to}, {base}, {register_operand(base), imm(amount)});
            return;
        }
        if (!amount && to != base) word(Op::Mov, {to}, {base}, {register_operand(base)});
        for (unsigned shift = 0; shift < 32; shift += 8) {
            auto part = amount & (255U << shift);
            if (!part) continue;
            word(delta < 0 ? Op::Sub : Op::Add, {to}, {base}, {register_operand(base), imm(part)});
            base = to;
        }
    }
    void frame_access(Instruction& i) {
        const auto index = i.may_store ? 1U : 0U;
        const auto* at = std::get_if<machine::StackSlotOperand>(&i.operands[index]);
        if (!at) return;
        using Kind = machine::StackSlotKind;
        const auto& slot = function_.stack_slots[at->slot.value];
        auto base = hard(function_.frame.has_frame_pointer && slot.kind != Kind::OutgoingArgument ? fp : sp);
        auto offset = static_cast<std::int64_t>(*slot.frame_offset) + at->offset;
        const auto& program = *function_.frame.program;
        if (encoding.t16) {
            const bool aligned = program.target_stack_effects && slot.kind != Kind::Spill && slot.kind != Kind::IncomingArgument &&
                                 slot.kind != Kind::OutgoingArgument;
            if (aligned) {
                const auto mask = program.body_alignment - 1;
                const auto shift = std::countr_zero(program.body_alignment);
                thumb_address(scratch, base, mask + (offset & ~std::int64_t(mask)));
                word(Op::Lsr, {scratch}, {scratch}, {register_operand(scratch), imm(shift)});
                word(Op::Lsl, {scratch}, {scratch}, {register_operand(scratch), imm(shift)});
                offset &= mask;
                base = scratch;
            }
            if (i.opcode == Op::StackAddress) {
                debug_anchor();
                if (base == scratch) {
                    word(Op::Mov, {i.defs[0]}, {base}, {register_operand(base)});
                    thumb_bump(i.defs[0], offset);
                } else thumb_address(i.defs[0], base, offset);
                keep_ = false;
                return;
            }
            if (!(base.id == sp ? encoding.sp_offset(opcode(i.opcode), offset) :
                  base.id < 8 && encoding.displacement(opcode(i.opcode), offset))) {
                if (base == scratch) thumb_bump(scratch, offset);
                else thumb_address(scratch, base, offset);
                base = scratch;
                offset = 0;
            }
            i.uses.push_back(base);
            i.operands[index] = register_operand(base);
            i.operands.push_back(imm(offset));
            return;
        }
        if (program.target_stack_effects && slot.kind != Kind::IncomingArgument && slot.kind != Kind::OutgoingArgument) {
            const auto mask = program.body_alignment - 1;
            add(hard(ip), base, mask);
            base = hard(ip);
            for (unsigned shift = 0; shift < 32; shift += 8) {
                if (auto part = mask & (255U << shift))
                    word(Op::Bic, {base}, {base}, {register_operand(base), imm(part)});
            }
        }
        if (i.opcode == Op::StackAddress) {
            debug_anchor();
            add(i.defs[0], base, offset);
            keep_ = false;
            return;
        }
        if (i.opcode == Op::Nload || i.opcode == Op::Nstore) {
            if (offset) {
                add(hard(ip), base, offset);
                base = hard(ip);
            }
            i.uses.push_back(base);
            i.operands = {register_operand(base)};
            return;
        }
        if (!encoding.displacement(opcode(i.opcode), offset)) {
            add(hard(ip), base, offset);
            base = hard(ip);
            offset = 0;
        }
        i.uses.push_back(base);
        i.operands[index] = register_operand(base);
        i.operands.push_back(imm(offset));
    }
    void copy(Instruction& i) override {
        i.kind = machine::InstructionKind::Target;
        if (i.defs.empty() || i.uses.empty()) {
            const bool load = !i.defs.empty();
            const auto data = load ? i.defs.front() : i.uses.front();
            i.opcode = data.mode.bits == 128 || high_lane(data) ? (load ? Op::Nload : Op::Nstore) :
                       floating(data.id) ? (load ? Op::Vldr : Op::Vstr) : access(load, (data.mode.bits + 7U) / 8);
            if (!load) i.operands.insert(i.operands.begin(), register_operand(data));
            frame_access(i);
        } else if (i.defs.front().id == i.uses.front().id) {
            debug_anchor();
            keep_ = false;
        } else {
            // D registers carry ABI values even on single-precision units.
            // VMOV.F64 is absent, but each D aliases two adjacent S registers.
            if (single_only && floating(i.defs[0].id) && floating(i.uses[0].id) && i.defs[0].mode.bits == 64) {
                debug_anchor();
                const auto from = hard(i.uses[0].id);
                word(Op::Vcopy, {hard(i.defs[0].id)}, {from}, {register_operand(from)});
                i.defs[0] = hard(i.defs[0].id + 1);
                i.uses[0] = hard(i.uses[0].id + 1);
                i.debug_continuation = true;
            }
            if ((high_lane(i.defs.front()) || high_lane(i.uses.front())) &&
                floating(i.defs.front().id) && floating(i.uses.front().id)) {
                debug_anchor();
                word(Op::Vmov, {hard(ip)}, {i.uses[0]}, {register_operand(i.uses[0])});
                i.uses[0] = hard(ip);
                i.debug_continuation = true;
            }
            i.opcode = floating(i.defs.front().id) != floating(i.uses.front().id) ? Op::Vmov :
                       floating(i.defs.front().id) ? Op::Vcopy : Op::Mov;
            i.operands = {register_operand(i.uses.front())};
        }
    }
    void branch(Instruction& i, bool inverted) override {
        i.opcode = Op::Bcc;
        if (inverted) std::get<machine::ImmediateOperand>(i.operands[0]).value ^= 1;
    }
    void protect_tail_target(Instruction& i) override {
        if (encoding.t16) return; // thumb1_words handles both kinds of sibling transfer.
        auto& dest = std::get<machine::RegisterOperand>(i.operands.front()).value;
        if (dest.id < 4 || dest.id == ip) return;
        // All four argument registers may be occupied. IP survives
        // the epilogue and no frame reference remains to need it.
        word(Op::Mov, {hard(ip)}, {dest}, {register_operand(dest)});
        dest = i.uses[0] = hard(ip);
    }
    void trap(Instruction& i) override { i.opcode = Op::Trap; }
    void reclaim_arguments(std::uint64_t n) override { add(hard(sp), hard(sp), -static_cast<std::int64_t>(n)); }
    void release_arguments(std::uint64_t n) override { add(hard(sp), hard(sp), static_cast<std::int64_t>(n)); }

    // Align the divisor with the leading dividend bit. While it is
    // above its initial value every right shift is exact.
    void aligned_divide(const Instruction& i) {
        const auto q = i.defs[0], r = i.defs[1], scaled = i.defs[2], d = i.uses[1], flags = hard(apsr);
        const auto loop = imm(next_label++), done = imm(next_label++);
        const auto reg = register_operand;
        if (r != i.uses[0]) word(Op::Mov, {r}, {i.uses[0]}, {i.operands[0]});
        word(Op::Mov, {q}, {}, {imm(0)});
        compare(r, d);
        word(Op::Bcc, {}, {flags}, {imm(Cc), done});
        word(Op::Cmp, {flags}, {d}, {reg(d), imm(0)});
        word(Op::Bcc, {}, {flags}, {imm(Eq), done});
        if (has_clz) {
            word(Op::Clz, {q}, {r}, {reg(r)});
            word(Op::Clz, {scaled}, {d}, {reg(d)});
            word(Op::Sub, {q}, {scaled, q}, {reg(scaled), reg(q)});
            word(Op::Lsl, {scaled}, {d, q}, {reg(d), reg(q)});
        } else {
            // Test before doubling so even a full-width dividend cannot
            // overflow the aligned divisor.
            const auto align = imm(next_label++);
            word(Op::Lsr, {q}, {r}, {reg(r), imm(1)});
            word(Op::Mov, {scaled}, {d}, {reg(d)});
            compare(scaled, q);
            const auto ready = imm(next_label++);
            word(Op::Bcc, {}, {flags}, {imm(Hi), ready});
            word(Op::Label, {}, {}, {align});
            word(Op::Add, {scaled}, {scaled}, {reg(scaled), reg(scaled)});
            compare(scaled, q);
            word(Op::Bcc, {}, {flags}, {imm(Ls), align});
            word(Op::Label, {}, {}, {ready});
        }
        word(Op::Mov, {q}, {}, {imm(0)});
        word(Op::Label, {}, {}, {loop});
        if (encoding.t16) {
            const auto skip = imm(next_label++);
            word(Op::Add, {q}, {q}, {reg(q), reg(q)});
            compare(r, scaled);
            word(Op::Bcc, {}, {flags}, {imm(Cc), skip});
            word(Op::Sub, {r}, {r, scaled}, {reg(r), reg(scaled)});
            word(Op::Add, {q}, {q}, {reg(q), imm(1)});
            word(Op::Label, {}, {}, {skip});
        } else {
            compare(r, scaled);
            word(Op::SubCs, {r}, {r, scaled, flags}, {reg(r), reg(scaled)});
            word(Op::Adc, {q}, {q, flags}, {reg(q), reg(q)});
        }
        word(Op::Lsr, {scaled}, {scaled}, {reg(scaled), imm(1)});
        compare(scaled, d);
        word(Op::Bcc, {}, {flags}, {imm(Cs), loop});
        word(Op::Label, {}, {}, {done});
    }

    // At iteration k the partial remainder has at most k bits. The next
    // dividend bit therefore shifts in without overflow, including k=31.
    void divide(const Instruction& i) {
        const auto q = i.defs[0], r = i.defs[1], count = i.defs[2], d = i.uses[1], flags = hard(apsr);
        const auto label = imm(next_label++);
        const auto reg = register_operand;
        if (q != i.uses[0]) word(Op::Mov, {q}, {i.uses[0]}, {i.operands[0]});
        word(Op::Mov, {r}, {}, {imm(0)});
        word(Op::Mov, {count}, {}, {imm(32)});
        word(Op::Label, {}, {}, {label});
        word(Op::Adds, {q, flags}, {q}, {reg(q), reg(q)});
        word(Op::Adc, {r}, {r, flags}, {reg(r), reg(r)});
        word(Op::Cmp, {flags}, {r, d}, {reg(r), reg(d)});
        if (encoding.t16) {
            const auto skip = imm(next_label++);
            word(Op::Bcc, {}, {flags}, {imm(Cc), skip});
            word(Op::Sub, {r}, {r, d}, {reg(r), reg(d)});
            word(Op::Add, {q}, {q}, {reg(q), imm(1)});
            word(Op::Label, {}, {}, {skip});
        } else {
            word(Op::SubCs, {r}, {r, d, flags}, {reg(r), reg(d)});
            word(Op::Adc, {q}, {q, flags}, {reg(q), imm(0)});
        }
        word(Op::Subs, {count, flags}, {count}, {reg(count), imm(1)});
        word(Op::Bcc, {}, {flags}, {imm(Ne), label});
    }
    void compare(Register a, Register b) {
        word(Op::Cmp, {hard(apsr)}, {a, b}, {register_operand(a), register_operand(b)});
    }
    void guard(unsigned condition) {
        const auto valid = imm(next_label++);
        word(Op::Bcc, {}, {hard(apsr)}, {imm(condition), valid});
        word(Op::Trap, {}, {}, {});
        word(Op::Label, {}, {}, {valid});
    }
    void materialize(Register to, unsigned n) {
        word(encoding.modified(n) ? Op::Mov : Op::Literal, {to}, {}, {imm(n)});
    }
    void allocate(const Instruction& i) {
        const auto get = [&](unsigned n) { return static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands[n]).value); };
        const auto alignment = std::max({8U, function_.frame.outgoing_argument_alignment, get(2)});
        const auto a = i.clobbers[1], b = i.clobbers[2], bytes = i.uses[0], stack = hard(sp), to = i.defs[0];
        const auto reg = register_operand;
        // The outgoing argument area stays at sp, below the new object.
        const auto outgoing = function_.frame.outgoing_argument_size;
        const auto offset = (outgoing + alignment - 1) & ~(alignment - 1), gap = offset - outgoing;
        const bool rounds = gap || alignment > 8 || get(3) < alignment;
        // No stack ends in the first page of memory.
        const bool fits = get(1) && get(1) + gap + (rounds ? alignment - 1 : 0) <= 4096;
        const auto subtract = [&](Register dest, Register from, Register amount) {
            if (!fits) {
                compare(from, amount);
                guard(Cs);
            }
            word(Op::Sub, {dest}, {from, amount}, {reg(from), reg(amount)});
        };
        if (fits && !rounds && !encoding.t16) subtract(stack, stack, bytes);
        else {
            if (encoding.t16) {
                word(Op::Mov, {b}, {stack}, {reg(stack)});
                subtract(a, b, bytes);
            } else subtract(a, stack, bytes);
            if (gap) {
                materialize(b, gap);
                subtract(a, a, b);
            }
            if (rounds && encoding.t16) {
                materialize(b, alignment - 1);
                word(Op::Bic, {a}, {a, b}, {reg(a), reg(b)});
            } else if (rounds) for (unsigned shift = 0; shift < 32; shift += 8)
                if (auto part = (alignment - 1) & (255U << shift)) word(Op::Bic, {a}, {a}, {reg(a), imm(part)});
            word(Op::Mov, {stack}, {a}, {reg(a)});
        }
        if (offset && (encoding.t16 ? offset < 1024 : encoding.modified(offset)))
            word(Op::Add, {to}, {stack}, {reg(stack), imm(offset)});
        else {
            // The result can take the register of a temporary.
            const auto amount = to == b ? a : b;
            if (offset) materialize(amount, offset);
            word(Op::Mov, {to}, {stack}, {reg(stack)});
            if (offset) word(Op::Add, {to}, {to, amount}, {reg(to), reg(amount)});
        }
    }

    // Expand only after allocation. The retry loop must never contain
    // reloads or spill stores that can disturb the exclusive monitor.
    void atomic(const Instruction& i) {
        using A = mir::AtomicOperation;
        using B = mir::BinaryOperation;
        const auto get = [&](unsigned n) { return std::get<machine::ImmediateOperand>(i.operands[n]).value; };
        const auto op = static_cast<A>(get(0));
        const auto bits = static_cast<unsigned>(get(1));
        const auto binary = static_cast<B>(get(2));
        const auto old = i.defs[0], next = i.defs[1], address = i.uses[0], rhs = i.uses.back();
        const auto tmp = hard(ip), flags = hard(apsr);
        const auto reg = register_operand;
        const auto retry = imm(next_label++), fail = imm(next_label++), done = imm(next_label++);
        const auto compute = [&](Op code, Register dest, Register x, Register y) {
            word(code, {dest}, {x, y}, {reg(x), reg(y)});
        };
        if (op == A::CompareExchange)
            word(access(true, bits / 8), {next}, {i.uses[1]}, {reg(i.uses[1]), imm(0)}).may_load = true;
        word(Op::Label, {}, {}, {retry});
        const auto read = bits == 8 ? Op::Ldrexb : bits == 16 ? Op::Ldrexh : Op::Ldrex;
        word(read, {old}, {address}, {reg(address)}).may_load = true;
        auto data = next;
        switch (op) {
        case A::CompareExchange:
            compare(old, next);
            word(Op::Bcc, {}, {flags}, {imm(Ne), fail});
            [[fallthrough]];
        case A::Exchange: data = rhs; break;
        case A::FetchAdd: compute(Op::Add, next, old, rhs); break;
        case A::FetchSub: compute(Op::Sub, next, old, rhs); break;
        case A::FetchAnd: compute(Op::And, next, old, rhs); break;
        case A::FetchOr: compute(Op::Orr, next, old, rhs); break;
        case A::FetchXor: compute(Op::Eor, next, old, rhs); break;
        case A::FetchUpdate: {
            const bool sign = binary == B::SignedDivide || binary == B::SignedRemainder;
            auto x = old;
            if (bits < 32 && (sign || binary == B::ShiftRightArithmetic)) {
                word(bits == 8 ? Op::Sxtb : Op::Sxth, {next}, {old}, {reg(old)});
                x = next;
            }
            if (binary == B::Multiply) compute(Op::Mul, next, old, rhs);
            else if (binary == B::ShiftLeft) compute(Op::Lsl, next, old, rhs);
            else if (binary == B::ShiftRightLogical) compute(Op::Lsr, next, old, rhs);
            else if (binary == B::ShiftRightArithmetic) compute(Op::Asr, next, x, rhs);
            else if (encoding.idiv && (sign || binary == B::UnsignedDivide || binary == B::UnsignedRemainder)) {
                // IP is free until the exclusive store. Keep the signed
                // narrow dividend in next until MLS has read it.
                const bool rem = binary == B::SignedRemainder || binary == B::UnsignedRemainder;
                compute(sign ? Op::Sdiv : Op::Udiv, rem ? tmp : next, x, rhs);
                if (rem) word(Op::Mls, {next}, {tmp, rhs, x}, {reg(tmp), reg(rhs), reg(x)});
            } else if (i.defs.size() >= 4) {
                const bool rem = binary == B::SignedRemainder || binary == B::UnsignedRemainder;
                auto y = rhs;
                if (sign) {
                    y = i.defs[4];
                    word(Op::Asr, {tmp}, {x}, {reg(x), imm(31)});
                    compute(Op::Eor, next, x, tmp);
                    compute(Op::Sub, next, next, tmp);
                    x = next;
                    word(Op::Asr, {tmp}, {rhs}, {reg(rhs), imm(31)});
                    compute(Op::Eor, y, rhs, tmp);
                    compute(Op::Sub, y, y, tmp);
                }
                Instruction div;
                div.uses = {x, y};
                div.operands = {reg(x), reg(y)};
                div.defs = {next, i.defs[2], i.defs[3]};
                divide(div);
                data = rem ? i.defs[2] : next;
                if (sign) {
                    word(Op::Asr, {tmp}, {old}, {reg(old), imm(bits - 1)});
                    if (!rem) {
                        word(Op::Asr, {y}, {rhs}, {reg(rhs), imm(31)});
                        compute(Op::Eor, tmp, tmp, y);
                    }
                    compute(Op::Eor, data, data, tmp);
                    compute(Op::Sub, data, data, tmp);
                }
            } else diagnostics_.error(i.location, "unsupported ARM atomic update");
            break;
        }
        default: diagnostics_.error(i.location, "unsupported ARM atomic operation"); return;
        }
        const auto write = bits == 8 ? Op::Strexb : bits == 16 ? Op::Strexh : Op::Strex;
        word(write, {tmp}, {data, address}, {reg(data), reg(address)}).may_store = true;
        word(Op::Cmp, {flags}, {tmp}, {reg(tmp), imm(0)});
        word(Op::Bcc, {}, {flags}, {imm(Ne), retry});
        if (op == A::CompareExchange) {
            materialize(old, 1);
            word(Op::B, {}, {}, {done});
            word(Op::Label, {}, {}, {fail});
            word(Op::Clrex, {}, {}, {});
            word(access(false, bits / 8), {}, {old, i.uses[1]}, {reg(old), reg(i.uses[1]), imm(0)}).may_store = true;
            materialize(old, 0);
            word(Op::Label, {}, {}, {done});
        }
    }
    void atomic_pair(const Instruction& i) {
        using A = mir::AtomicOperation;
        const auto op = static_cast<A>(std::get<machine::ImmediateOperand>(i.operands[0]).value);
        const auto old = i.defs[0], high = i.defs[1], base = i.uses[0], tmp = hard(ip), flags = hard(apsr);
        const auto reg = register_operand;
        const auto retry = imm(next_label++), fail = imm(next_label++), done = imm(next_label++);
        word(Op::Label, {}, {}, {retry});
        word(Op::Ldrexd, {old, high}, {base}, {reg(base)}).may_load = true;
        if (op == A::Load) {
            word(Op::Clrex, {}, {}, {});
            return;
        }
        auto lo = i.uses[i.uses.size() - 2], hi = i.uses.back();
        if (op == A::CompareExchange) {
            for (unsigned n = 0; n < 2; ++n) {
                word(Op::Ldr, {tmp}, {i.uses[1]}, {reg(i.uses[1]), imm(n * 4)}).may_load = true;
                compare(i.defs[n], tmp);
                word(Op::Bcc, {}, {flags}, {imm(Ne), fail});
            }
        } else if (i.defs.size() > 2) {
            if (op == A::FetchAdd || op == A::FetchSub) {
                const bool add = op == A::FetchAdd;
                word(add ? Op::Adds : Op::Subs, {i.defs[2], flags}, {old, lo}, {reg(old), reg(lo)});
                word(add ? Op::Adc : Op::Sbc, {i.defs[3]}, {high, hi, flags}, {reg(high), reg(hi)});
            } else {
                const auto code = op == A::FetchAnd ? Op::And : op == A::FetchOr ? Op::Orr : Op::Eor;
                word(code, {i.defs[2]}, {old, lo}, {reg(old), reg(lo)});
                word(code, {i.defs[3]}, {high, hi}, {reg(high), reg(hi)});
            }
            lo = i.defs[2];
            hi = i.defs[3];
        }
        word(Op::Strexd, {tmp}, {lo, hi, base}, {reg(lo), reg(hi), reg(base)}).may_store = true;
        word(Op::Cmp, {flags}, {tmp}, {reg(tmp), imm(0)});
        word(Op::Bcc, {}, {flags}, {imm(Ne), retry});
        if (op == A::CompareExchange) {
            materialize(old, 1);
            word(Op::B, {}, {}, {done});
            word(Op::Label, {}, {}, {fail});
            word(Op::Clrex, {}, {}, {});
            for (unsigned n = 0; n < 2; ++n)
                word(Op::Str, {}, {i.defs[n], i.uses[1]}, {reg(i.defs[n]), reg(i.uses[1]), imm(n * 4)}).may_store = true;
            materialize(old, 0);
            word(Op::Label, {}, {}, {done});
        }
    }
    void word_copy(Instruction& i) {
        debug_anchor();
        keep_ = false;
        auto left = std::get<machine::ImmediateOperand>(i.operands[0]).value;
        const auto update = std::get<machine::ImmediateOperand>(i.operands[1]).value;
        auto to = i.uses[0], from = i.uses[1];
        auto& regs = i.defs;
        // A base still live on exit needs a private cursor for repeated
        // lists. Do not spend the last pair on cursors.
        if (left > regs.size() && regs.size() >= static_cast<unsigned>(4 - std::popcount(update))) {
            for (unsigned k : {0U, 1U}) {
                if (update & (1U << k)) continue;
                auto& base = k ? from : to;
                const auto temp = regs.back();
                regs.pop_back();
                word(Op::Mov, {temp}, {base}, {register_operand(base)});
                base = temp;
            }
        }
        const bool advance = (to != i.uses[0] || (update & 1)) && (from != i.uses[1] || (update & 2));
        while (left >= 2 && regs.size() >= 2 && (advance || left <= regs.size())) {
            const auto count = static_cast<unsigned>(std::min<std::size_t>(left, regs.size()));
            left -= count;
            auto& load = word(Op::Ldm, {}, {from}, {register_operand(from), imm(0), imm(count)});
            load.may_load = true;
            load.defs.assign(regs.begin(), regs.begin() + count);
            if (left) load.defs.push_back(from);
            auto& store = word(Op::Stm, {}, {}, {register_operand(to), imm(0), imm(count)});
            store.may_store = true;
            store.uses.assign(regs.begin(), regs.begin() + count);
            store.uses.push_back(to);
            if (left) store.defs.push_back(to);
        }
        // With no room for two cursors, T32 pairs still reach both
        // arrays by displacement. Otherwise use the guaranteed scratch.
        for (unsigned off = 0; left; ) {
            const auto r = regs.front();
            if (encoding.thumb && left >= 2 && regs.size() >= 2) {
                word(Op::Ldrd, {r, regs[1]}, {from}, {register_operand(from), imm(off)}).may_load = true;
                word(Op::Strd, {}, {r, regs[1], to}, {register_operand(to), imm(off)}).may_store = true;
                left -= 2;
                off += 8;
            } else {
                word(Op::Ldr, {r}, {from}, {register_operand(from), imm(off)}).may_load = true;
                word(Op::Str, {}, {r, to}, {register_operand(r), register_operand(to), imm(off)}).may_store = true;
                --left;
                off += 4;
            }
        }
    }
    void select_target(Instruction& i) override {
        if (i.opcode == Op::Nextract || i.opcode == Op::Ninsert) {
            const bool write = i.opcode == Op::Ninsert;
            const auto scalar = write ? i.uses[1] : i.defs[0];
            if (floating(scalar.id)) {
                if (write && i.defs[0] != i.uses[0]) {
                    debug_anchor();
                    word(Op::Vcopy, {i.defs[0]}, {i.uses[0]}, {register_operand(i.uses[0])});
                    i.debug_continuation = true;
                }
                // Allocation has settled the Q/S overlap. A transfer of
                // one S lane is an ordinary scalar copy, including the
                // high bank fallback for a D without S names.
                const auto index = std::get<machine::ImmediateOperand>(i.operands[write ? 3 : 2]).value;
                const auto data = write ? i.defs[0] : i.uses[0];
                const auto lane = hard(data.id + static_cast<unsigned>(index) * (scalar.mode.bits / 32), scalar.mode.bits);
                i.defs = {write ? lane : scalar};
                i.uses = {write ? scalar : lane};
                i.ties.clear();
                copy(i);
                return;
            }
        }
        switch (opcode(i.opcode)) {
        case Op::WordCopy: word_copy(i); return;
        case Op::Boolean: case Op::Select: {
            debug_anchor();
            const auto to = i.defs.front();
            const auto test = std::get<machine::ImmediateOperand>(i.operands.back()).value;
            if (encoding.t16) {
                // SBC of a register with itself gives the borrow mask.
                // Negate it for CC or increment it for CS.
                if (i.opcode == Op::Boolean && (test == Cc || test == Cs)) {
                    const auto flags = hard(apsr);
                    word(Op::Sbcs, {to, flags}, {to, to, flags}, {register_operand(to), register_operand(to)});
                    if (test == Cc) word(Op::Rsbs, {to, flags}, {to}, {register_operand(to), imm(0)});
                    else word(Op::Adds, {to, flags}, {to}, {register_operand(to), imm(1)});
                    keep_ = false;
                    return;
                }
                // Skip a single move when one arm already occupies
                // the result. MOV on v6 can preload it without flags.
                if (i.opcode == Op::Select && (to == i.uses[0] || to == i.uses[1] || encoding.low_move)) {
                    const unsigned kept = to == i.uses[1];
                    if (i.uses[kept] != to) word(Op::Mov, {to}, {i.uses[kept]}, {i.operands[kept]});
                    const auto done = imm(next_label++);
                    word(Op::Bcc, {}, {hard(apsr)}, {immediate_operand(test ^ kept), done});
                    word(Op::Mov, {to}, {i.uses[1 - kept]}, {i.operands[1 - kept]});
                    word(Op::Label, {}, {}, {done});
                    keep_ = false;
                    return;
                }
                const auto otherwise = imm(next_label++), done = imm(next_label++);
                word(Op::Bcc, {}, {hard(apsr)}, {immediate_operand(test ^ 1), otherwise});
                const auto arm = [&](unsigned n) {
                    if (i.opcode == Op::Boolean) word(Op::Mov, {to}, {}, {imm(1 - n)});
                    else if (i.uses[n] != to) word(Op::Mov, {to}, {i.uses[n]}, {i.operands[n]});
                };
                arm(0);
                word(Op::B, {}, {}, {done});
                word(Op::Label, {}, {}, {otherwise});
                arm(1);
                word(Op::Label, {}, {}, {done});
                keep_ = false;
                return;
            }
            for (unsigned n : {0U, 1U}) {
                if (i.opcode == Op::Boolean)
                    word(Op::MovCc, {to}, {hard(apsr), to}, {imm(1 - n), immediate_operand(test ^ n)});
                else if (i.uses[n].id == to.id) continue;
                else if (single_only && floating(to.id) && to.mode.bits == 64) {
                    for (unsigned lane : {0U, 1U}) {
                        const auto dest = hard(to.id + lane);
                        const auto src = hard(i.uses[n].id + lane);
                        word(Op::Vselect, {dest}, {hard(apsr), dest, src}, {register_operand(src), immediate_operand(test ^ n)});
                    }
                } else
                    word(floating(to.id) ? Op::Vselect : Op::MovCc, {to}, {hard(apsr), to, i.uses[n]}, {i.operands[n], immediate_operand(test ^ n)});
            }
            keep_ = false;
            return;
        }
        case Op::Divide:
            debug_anchor();
            if (short_divide) aligned_divide(i);
            else divide(i);
            keep_ = false;
            return;
        case Op::ReadSp: case Op::StackSave:
            i.opcode = Op::Mov;
            i.uses = {hard(sp)};
            i.operands = {register_operand(hard(sp))};
            return;
        case Op::StackRestore:
            i.opcode = Op::Mov;
            i.defs = {hard(sp)};
            return;
        case Op::Allocate: debug_anchor(); allocate(i); keep_ = false; return;
        case Op::SignalFence: keep_ = false; return;
        case Op::AtomicPair: debug_anchor(); atomic_pair(i); keep_ = false; return;
        case Op::Atomic: debug_anchor(); atomic(i); keep_ = false; return;
        case Op::Vmov:
            // Keep the Q register whole until the allocator has chosen
            // both consecutive D registers. The banks are disjoint.
            if (i.defs.size() != 4 && i.uses.size() != 4) return;
            debug_anchor();
            for (unsigned n : {0U, 2U}) {
                if (i.defs.size() == 4) {
                    const auto d = hard(i.uses[0].id + n, 64);
                    word(Op::Vmov, {i.defs[n], i.defs[n + 1]}, {d}, {register_operand(d)});
                } else {
                    const auto d = hard(i.defs[0].id + n, 64);
                    word(Op::Vmov, {d}, {i.uses[n], i.uses[n + 1]},
                         {register_operand(i.uses[n]), register_operand(i.uses[n + 1])});
                }
            }
            keep_ = false;
            return;
        case Op::Bfi:
            if (i.defs[0] != i.uses[0]) {
                debug_anchor();
                word(Op::Mov, {i.defs[0]}, {i.uses[0]}, {register_operand(i.uses[0])});
                i.uses[0] = i.defs[0];
                i.debug_continuation = true;
            }
            return;
        case Op::Nsxtl: case Op::Nuxtl:
            i.uses[0] = hard(i.uses[0].id + 2 * static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands[2]).value), 64);
            i.operands[0] = register_operand(i.uses[0]);
            i.operands.pop_back();
            return;
        case Op::NldFields: case Op::NstFields: {
            // VLD3/4 and VST3/4 transfer one D per field. For Q
            // columns use alternate Ds and advance after the low half.
            if (i.ties.empty()) return;
            const auto next = i.defs.back();
            const bool store = i.opcode == Op::NstFields;
            debug_anchor();
            if (next != i.uses[0])
                word(Op::Mov, {next}, {i.uses[0]}, {register_operand(i.uses[0])});
            i.ties.clear();
            i.defs.pop_back();
            i.uses[0] = next;
            i.operands[0] = register_operand(next);
            auto low = i;
            auto& lo = store ? low.uses : low.defs;
            auto& hi = store ? i.uses : i.defs;
            for (unsigned n = store; n < lo.size(); ++n) {
                lo[n] = hard(lo[n].id, 64);
                hi[n] = hard(hi[n].id + 2, 64);
            }
            low.defs.push_back(next);
            low.operands.push_back(imm(1));
            extra_.push_back(std::move(low));
            i.debug_continuation = true;
            return;
        }
        case Op::Nxtn: case Op::Nsqxtn: case Op::Nuqxtn: case Op::Nsqxtun:
        case Op::NshiftNarrow: case Op::NroundNarrow: {
            // A narrowing operation writes one D per source. Keep the
            // pair together through allocation to place both halves.
            const auto base = i.defs[0].id;
            debug_anchor();
            auto low = i;
            low.defs[0] = hard(base, 64);
            low.uses.pop_back();
            low.operands.erase(low.operands.begin() + 1);
            i.defs[0] = hard(base + 2, 64);
            i.uses.erase(i.uses.begin());
            i.operands.erase(i.operands.begin());
            i.debug_continuation = true;
            extra_.push_back(std::move(low));
            return;
        }
        case Op::Nzip: case Op::Nuzp: case Op::Ntrn:
            for (unsigned n = 0; n < 2; ++n) if (i.defs[n] != i.uses[n]) {
                debug_anchor();
                word(Op::Vcopy, {i.defs[n]}, {i.uses[n]}, {register_operand(i.uses[n])});
                i.uses[n] = i.defs[n];
                i.operands[n] = register_operand(i.defs[n]);
                i.debug_continuation = true;
            }
            return;
        case Op::Nsmull: case Op::Numull:
        case Op::Nsmlal: case Op::Numlal: {
            const auto high = std::get<machine::ImmediateOperand>(i.operands.back()).value;
            for (auto n = i.uses.size() - 2; n < i.uses.size(); ++n) {
                i.uses[n] = hard(i.uses[n].id + (high && i.uses[n].mode.bits == 128 ? 2 : 0), 64);
                i.operands[n] = register_operand(i.uses[n]);
            }
            i.operands.pop_back();
            if (i.uses.size() == 2) return;
            [[fallthrough]];
        }
        case Op::Npadal: case Op::Nspadal:
        case Op::Vmla: case Op::Vmls: case Op::Vnmls:
        case Op::Ninsert: case Op::Nselect: case Op::Nmla: case Op::Nmls: case Op::Nfma: case Op::Nfmla:
            if (i.defs[0] != i.uses[0]) {
                debug_anchor();
                word(Op::Vcopy, {i.defs[0]}, {i.uses[0]}, {register_operand(i.uses[0])});
                i.uses[0] = i.defs[0];
                i.operands[0] = register_operand(i.defs[0]);
                i.debug_continuation = true;
            }
            return;
        case Op::Smlal: case Op::Umlal: case Op::Umaal:
        case Op::Builtin:
            for (auto tie : i.ties) {
                const auto dst = i.defs[tie.definition], src = i.uses[tie.use];
                if (dst.id == src.id) continue;
                word(Op::Mov, {dst}, {src}, {register_operand(src)});
                i.uses[tie.use] = dst;
            }
            return;
        default:
            if (memory(opcode(i.opcode)) || i.opcode == Op::StackAddress) frame_access(i);
        }
    }
};

// A lone pool entry and its load occupy the same space as a wide
// immediate pair. Retain a shared entry when it saves space.
void constants(machine::Function& f, bool compact) {
    std::map<unsigned, unsigned> counts;
    const auto literal = [](const Instruction& i) -> std::optional<unsigned> {
        if (i.opcode != Op::Literal) return {};
        if (const auto* n = std::get_if<machine::ImmediateOperand>(&i.operands[0]))
            return static_cast<unsigned>(n->value);
        return {};
    };
    for (const auto& block : f.blocks) for (const auto& i : block.instructions)
        if (auto n = literal(i)) ++counts[*n];
    if (counts.empty()) return;
    // A literal keeps the loop body one word shorter on every trip.
    const auto depths = native::loop_depths(f);
    for (auto& block : f.blocks) {
        std::vector<Instruction> words;
        for (auto& i : block.instructions) {
            const auto n = literal(i);
            // A short literal and its word can beat MOVW + MOVT by
            // a halfword even when no other load shares the entry.
            const bool pair = !compact || !n || i.defs[0].id >= 8;
            if (n && (*n <= 65535 || (pair && !depths[block.id.value] && counts[*n] == 1))) {
                i.opcode = Op::Movw;
                i.operands = {imm(*n & 65535)};
                if (*n > 65535) {
                    if (words.empty()) {
                        words.reserve(block.instructions.size() + 1);
                        std::move(block.instructions.data(), &i, std::back_inserter(words));
                    }
                    words.push_back(i);
                    i.opcode = Op::Movt;
                    i.uses = i.defs;
                    i.operands = {imm(*n >> 16)};
                    i.debug_continuation = true;
                }
            }
            if (!words.empty()) words.push_back(std::move(i));
        }
        if (!words.empty()) block.instructions.swap(words);
    }
}

// Only the integer staging register dies here. In particular, never
// infer that a VFP lane is dead from the liveness of a double's start.
bool bank_move(const Instruction& i) {
    return (i.opcode == Op::Vmov || native::plain_copy(i)) && i.defs.size() == 1 &&
           i.uses.size() == 1 && i.defs[0].mode.bits == 32 && i.uses[0].mode.bits == 32 &&
           floating(i.defs[0].id) != floating(i.uses[0].id) && !i.has_side_effects && i.clobbers.empty();
}

// LDR + VMOV or VMOV + STR at a word-aligned frame address. Keep
// volatile and trapping accesses in their originally selected form.
void fold_bank_move(const machine::Function& f, Encoding encoding, Instruction& first,
                    Instruction& last, const native::LiveSet& out) {
    const bool load = first.may_load;
    auto& move = load ? last : first;
    auto& access = load ? first : last;
    if (!bank_move(move) || access.may_load == access.may_store || access.is_volatile_access ||
        access.may_be_unaligned || access.patch || access.frame_effect || access.may_trap ||
        !access.clobbers.empty() || (access.has_side_effects && !access.spill_value) || access.operands.empty()) return;
    if (access.kind != machine::InstructionKind::Copy && access.opcode != (load ? Op::Ldr : Op::Str)) return;
    const auto via = load ? move.uses.front() : move.defs.front();
    const auto data = load ? move.defs.front() : move.uses.front();
    auto& regs = load ? access.defs : access.uses;
    if (via.id >= sp || !floating(data.id) || out.contains(via.id) || regs.size() != 1 || regs.front() != via) return;
    const auto* at = std::get_if<machine::StackSlotOperand>(&access.operands.back());
    if (!at || !encoding.displacement(Op::Vldr, *f.stack_slots[at->slot.value].frame_offset + at->offset)) return;
    access.kind = machine::InstructionKind::Target;
    access.opcode = load ? Op::Vldr : Op::Vstr;
    regs.front() = data;
    if (!load) {
        const auto slot = *at;
        access.operands = {register_operand(data), slot};
        access.take_debug_place(first);
    }
    move = {};
}

void floating_transfers(machine::Function& f, Encoding encoding) {
    if (f.frame.program->target_stack_effects) return;
    const auto candidate = [](const auto& block) {
        return std::ranges::any_of(block.instructions, bank_move);
    };
    if (std::ranges::none_of(f.blocks, candidate)) return;
    const auto live = native::unit_liveness(f, fpscr + 1, [](const auto&) { return false; });
    for (auto& block : f.blocks) {
        if (!candidate(block)) continue;
        auto out = live.blocks[live.index(block.id)].out;
        auto& code = block.instructions;
        for (auto n = code.size(); n > 0; --n) {
            auto& last = code[n - 1];
            if (n > 1) fold_bank_move(f, encoding, code[n - 2], last, out);
            for (const auto r : last.defs) out.erase(r.id);
            for (const auto r : last.uses) out.insert(r.id);
        }
        std::erase_if(code, [](const auto& i) {
            return i.kind == machine::InstructionKind::Target && i.opcode.empty();
        });
    }
}

// Folding a later ADD advances the cursor early. Folding an earlier
// ADD delays it. Rebase any intervening accesses to the same cursor
// only after finding a legal pre- or post-indexed access.
bool straight_line(const Instruction& i) {
    const auto op = opcode(i.opcode);
    return i.kind == machine::InstructionKind::Target && !i.frame_effect && !i.patch &&
           i.clobbers.empty() && !i.has_side_effects && !i.is_volatile_access &&
           (op == Op::Literal || (op >= Op::Mov && op <= Op::Strh));
}

bool mentions(const std::vector<Register>& regs, Register r) {
    return std::ranges::any_of(regs, [&](auto v) { return v.id == r.id; });
}

void restrict_range(machine::Function& f, std::span<Instruction> code, std::size_t first, std::size_t last) {
    if (f.debug_states.empty()) return;
    const auto range = code.subspan(first, last - first + 1);
    native::restrict_locations(f, std::span(&range, 1));
}

// Parallel copies resolve overlaps at single-register granularity.
// Rejoin aligned runs after resolving cycles. A later lane can move up
// through another copy only if its source and destination are untouched.
void group_lanes(machine::Function& f, bool quads) {
    const auto single = [](const Instruction& i) {
        return i.kind == machine::InstructionKind::Copy && i.defs.size() == 1 && i.uses.size() == 1 &&
               floating(i.defs[0].id) && floating(i.uses[0].id) &&
               i.defs[0].mode.bits == 32 && i.uses[0].mode.bits == 32;
    };
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        for (std::size_t n = 0; n < code.size(); ++n) {
            auto& i = code[n];
            if (!single(i)) continue;
            const auto to = i.defs[0].id, from = i.uses[0].id;
            if ((to | from) & 1) continue;
            const auto width = quads && !((to | from) & 3) ? 4U : 2U;
            std::size_t match[4] = {n};
            unsigned count = 1;
            for (auto k = n + 1; k < code.size() && count < width; ++k) {
                const auto& j = code[k];
                if (!single(j)) break;
                auto dst = j.defs[0].id, src = j.uses[0].id;
                if (dst == to + count && src == from + count) match[count++] = k;
                else if (dst - from < width || dst - to < width || src - to < width) break;
            }
            if (count < 2) continue;
            if (count == 3) count = 2;
            restrict_range(f, code, n, match[count - 1]);
            for (unsigned j = 1; j < count; ++j) code[match[j]] = {};
            i.uses[0].mode.bits = i.defs[0].mode.bits = static_cast<std::uint16_t>(count * 32);
        }
        std::erase_if(code, [](const auto& i) {
            return i.kind == machine::InstructionKind::Target && i.opcode.empty();
        });
    }
}

// An unrolled access often has one base plus independent ADDs for
// offsets 16, 32, ... . A sequence of VLD1/VST1 writebacks implements
// the same address progression. Prove the final base value and the last
// use of every temporary before changing any address.
void stream_updates(machine::Function& f) {
    const auto access = [](const Instruction& i) {
        return (i.opcode == Op::Nload || i.opcode == Op::Nstore) && i.operands.size() == 1 &&
               !i.has_side_effects && !i.is_volatile_access && !i.frame_effect;
    };
    const auto size = [](const Instruction& i) {
        return (i.opcode == Op::Nstore ? i.uses[0] : i.defs[0]).mode.bits / 8U;
    };
    const auto live = native::unit_liveness(f, fpscr + 1, [](const auto&) { return false; },
                                              false, Op::DebugAnchor);
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        const auto& out = live.blocks[live.index(block.id)].out;
        const auto dead = [&](std::size_t after, Register r) {
            for (auto k = after + 1; k < code.size(); ++k) {
                const auto& i = code[k];
                // An elided self-copy can mark the end of a debug
                // location without replacing the return address in r0.
                if (i.opcode == Op::DebugAnchor) continue;
                if (mentions(i.uses, r)) return false;
                if (mentions(i.defs, r) || mentions(i.clobbers, r)) return true;
            }
            return !out.contains(r.id);
        };
        for (std::size_t start = 0; start < code.size(); ++start) {
            if (!access(code[start])) continue;
            const auto base = code[start].uses.back();
            if (base.id >= sp) continue;
            std::vector<std::size_t> transfers{start}, remove;
            auto next = size(code[start]);
            bool advance = false;
            for (auto k = start + 1; k < code.size(); ++k) {
                auto& i = code[k];
                if (i.opcode == Op::DebugAnchor) continue;
                if (i.kind != machine::InstructionKind::Target || i.patch || i.frame_effect ||
                    i.condition_predicate.valid() || !i.clobbers.empty()) break;
                if (!mentions(i.uses, base) && !mentions(i.defs, base)) continue;
                if (i.opcode != Op::Add || i.uses.size() != 1 || i.uses[0] != base || i.defs.size() != 1 ||
                    i.operands.size() != 2 || !straight_line(i)) break;
                const auto* offset = std::get_if<machine::ImmediateOperand>(&i.operands[1]);
                if (!offset || offset->value != next) break;
                const auto tmp = i.defs[0];
                if (tmp == base) {
                    advance = true;
                    remove.push_back(k);
                    break;
                }
                if (k + 1 == code.size() || !access(code[k + 1]) || code[k + 1].uses.back() != tmp ||
                    tmp.id >= sp || !dead(k + 1, tmp)) break;
                remove.push_back(k);
                transfers.push_back(++k);
                next += size(code[k]);
            }
            if (transfers.size() < 2 || (!advance && !dead(transfers.back(), base))) continue;
            restrict_range(f, code, start, std::max(transfers.back(), remove.back()));
            for (const auto index : remove) code[index] = {};
            for (const auto index : transfers) {
                auto& i = code[index];
                i.uses.back() = base;
                i.operands[0] = register_operand(base);
                if (advance || index != transfers.back()) {
                    i.operands.push_back(imm(size(i)));
                    i.defs.push_back(base);
                }
            }
        }
        std::erase_if(code, [](const Instruction& i) {
            return i.kind == machine::InstructionKind::Target && i.opcode.empty();
        });
        // Four consecutive D registers fit in one transfer.
        for (std::size_t k = 1; k < code.size(); ++k) {
            auto& a = code[k - 1];
            auto& b = code[k];
            if ((a.opcode != Op::Nload && a.opcode != Op::Nstore) || b.opcode != a.opcode ||
                a.operands.size() != 2 || b.operands.size() != 2 || a.uses.back() != b.uses.back() ||
                size(a) != 16 || size(b) != 16 || a.is_volatile_access || b.is_volatile_access ||
                a.has_side_effects || b.has_side_effects) continue;
            const bool store = a.opcode == Op::Nstore;
            auto& x = store ? a.uses : a.defs;
            const auto& y = store ? b.uses : b.defs;
            if (x.size() != 2 || y.size() != 2 || x[0].id + 4 != y[0].id) continue;
            restrict_range(f, code, k - 1, k);
            x.insert(x.begin() + 1, y[0]);
            a.operands.back() = imm(32);
            b = {};
            // VLD2/VST2 deinterleave/interleave the same four D
            // registers in one transfer. A store must be the last
            // use of the transposed values, including D and S views.
            if (store ? k < 2 : k + 1 == code.size()) continue;
            auto& shuffle = code[store ? k - 2 : k + 1];
            if (shuffle.opcode != (store ? Op::Nzip : Op::Nuzp) ||
                shuffle.defs[0] != x[0] || shuffle.defs[1] != x[1]) continue;
            const auto killed = [&](Register q) {
                if (!store) return true;
                for (auto n = k + 1; n < code.size(); ++n) {
                    for (auto u : code[n].uses) if (u.id - q.id < 4) return false;
                    for (auto d : code[n].defs) if (d.id - q.id < 4) return d == q;
                }
                for (unsigned j = 0; j != 4; ++j) if (out.contains(q.id + j)) return false;
                return true;
            };
            if (!killed(x[0]) || !killed(x[1])) continue;
            restrict_range(f, code, store ? k - 2 : k - 1, store ? k : k + 1);
            a.opcode = store ? Op::Nst2 : Op::Nld2;
            a.operands.back() = shuffle.operands[2];
            shuffle = {};
        }
        std::erase_if(code, [](const Instruction& i) {
            return i.kind == machine::InstructionKind::Target && i.opcode.empty();
        });
    }
}

void fold_updates(machine::Function& f, Encoding encoding) {
    std::vector<Instruction*> rebase;
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        for (std::size_t n = 0; n < code.size(); ++n) {
            auto& update = code[n];
            if ((update.opcode != Op::Add && update.opcode != Op::Sub) || !straight_line(update) ||
                update.uses.size() != 1 || update.defs != update.uses || update.operands.size() != 2) continue;
            const auto base = update.uses[0];
            if (base.id == sp || base.id >= pc) continue;
            const auto* step = std::get_if<machine::ImmediateOperand>(&update.operands[1]);
            if (!step || !step->value || step->value > 4095) continue;
            auto delta = static_cast<std::int64_t>(step->value);
            if (update.opcode == Op::Sub) delta = -delta;
            const auto fold = [&](bool earlier) {
                rebase.clear();
                const auto adjust = earlier ? -delta : delta;
                auto k = n;
                while (earlier ? k > 0 : k + 1 < code.size()) {
                    earlier ? --k : ++k;
                    auto& i = code[k];
                    if (i.opcode == Op::DebugAnchor || i.opcode.empty()) continue;
                    const auto op = opcode(i.opcode);
                    if (op >= Op::Nload && !i.has_side_effects && !i.is_volatile_access && !i.frame_effect &&
                        !i.patch && i.clobbers.empty() && !mentions(i.defs, base)) {
                        if (!mentions(i.uses, base)) continue;
                        // VLD1/VST1 advance by precisely the length of
                        // the register list. They cannot absorb offsets.
                        if (!earlier || !rebase.empty() || (op != Op::Nload && op != Op::Nstore) ||
                            i.uses.back() != base || i.operands.size() != 1) break;
                        const auto data = op == Op::Nload ? i.defs[0] : i.uses[0];
                        if (delta != data.mode.bits / 8) break;
                        i.defs.push_back(base);
                        i.operands.push_back(imm(delta));
                        restrict_range(f, code, k, n);
                        update = {};
                        return true;
                    }
                    // Private reloads and spills do not observe the
                    // updated cursor unless they explicitly name it.
                    if (mentions(i.defs, base)) break;
                    if (i.spill_value && !mentions(i.uses, base) && !i.frame_effect && !i.patch &&
                        i.clobbers.empty() && (op == Op::Ldr || op == Op::Str)) continue;
                    if (!straight_line(i)) break;
                    if (!mentions(i.uses, base)) continue;
                    const auto b = i.may_store ? 1U : 0U;
                    if (op < Op::Ldr || op > Op::Strh || i.operands.size() != b + 2 ||
                        i.uses[b] != base || (b && i.uses[0].id == base.id)) break;
                    const auto* offset = std::get_if<machine::ImmediateOperand>(&i.operands.back());
                    if (!offset) break;
                    const auto disp = static_cast<std::int64_t>(offset->value);
                    if (encoding.update(op, delta) && (!disp || disp == -adjust)) {
                        for (auto* word : rebase) {
                            auto& arg = word->operands.back();
                            arg = imm(static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(arg).value) + adjust);
                        }
                        i.operands.back() = imm(earlier ? disp : disp + delta);
                        i.operands.push_back(imm(delta));
                        i.defs.push_back(base);
                        restrict_range(f, code, std::min(n, k), std::max(n, k));
                        update = {};
                        return true;
                    }
                    if (!encoding.displacement(op, disp + adjust)) break;
                    rebase.push_back(&i);
                }
                return false;
            };
            if (!fold(true)) fold(false);
        }
        std::erase_if(code, [](const auto& i) {
            return i.kind == machine::InstructionKind::Target && i.opcode.empty();
        });
    }
}

// On little-endian ARM, S2n and S2n+1 are the low and high words of
// Dn. VLDR and VSTR need only word alignment for either width. Join
// adjacent fields after allocation, when the register pair is known.
void pair_floating_words(machine::Function& f) {
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        for (std::size_t n = 0; n + 1 < code.size(); ++n) {
            auto& i = code[n];
            const bool load = i.opcode == Op::Vldr;
            if (!load && i.opcode != Op::Vstr) continue;
            const unsigned b = load ? 0 : 1;
            const auto data = [load](const Instruction& word) { return load ? word.defs[0] : word.uses[0]; };
            const auto plain = [&](const Instruction& word) {
                return word.opcode == i.opcode && !word.has_side_effects && !word.is_volatile_access &&
                       !word.frame_effect && !word.patch && !word.may_be_unaligned && word.clobbers.empty() &&
                       word.defs.size() == 1 - b && word.uses.size() == b + 1 && word.operands.size() == b + 2 &&
                       std::holds_alternative<machine::ImmediateOperand>(word.operands.back()) &&
                       data(word).mode.bits == 32;
            };
            if (!plain(i)) continue;
            auto k = n + 1;
            while (k < code.size() && code[k].opcode == Op::DebugAnchor) ++k;
            if (k == code.size()) break;
            auto& j = code[k];
            if (!plain(j) || i.uses[b] != j.uses[b] || (data(i).id ^ data(j).id) != 1) continue;
            const bool reversed = data(i).id & 1;
            const auto& low = reversed ? j : i;
            const auto& high = reversed ? i : j;
            const auto offset = [](const Instruction& word) {
                return std::get<machine::ImmediateOperand>(word.operands.back()).value;
            };
            if (offset(low) + 4 != offset(high)) continue;
            restrict_range(f, code, n, k);
            const auto pair = hard(data(low).id, 64);
            i.operands.back() = low.operands.back();
            if (load) i.defs[0] = pair;
            else {
                i.uses[0] = pair;
                i.operands[0] = register_operand(pair);
            }
            j = {};
            n = k;
        }
        std::erase_if(code, [](const auto& i) {
            return i.kind == machine::InstructionKind::Target && i.opcode.empty();
        });
    }
}

// A jump to a block that only compares and branches takes a copy where it
// stands in front of one of the destinations, as on the way into a loop.
// Predication has chosen its arms by now, and needs their jumps.
void copy_tests(machine::Function& f) {
    const auto words = [](const machine::Block& block) {
        return std::views::filter(block.instructions, [](const auto& i) { return facts().emits_word(i); });
    };
    for (std::size_t n = 0; n + 1 < f.layout.size(); ++n) {
        auto& from = f.blocks[f.layout[n].value];
        if (from.instructions.empty() || from.instructions.back().kind != machine::InstructionKind::Branch ||
            from.instructions.back().opcode != Op::B) continue;
        const auto id = std::get<machine::BlockOperand>(from.instructions.back().operands[0]).target;
        auto& tested = f.blocks[id.value];
        std::vector<Instruction> test;
        for (const auto& i : words(tested)) if (test.size() < 3) test.push_back(i);
        if (id == from.id || tested.cold != from.cold || test.empty() || test.size() > 2 || test.back().opcode != Op::Bcc ||
            (test.size() == 2 && (predicate_condition(test[0]) || test[0].patch ||
                (test[0].opcode != Op::Cmp && test[0].opcode != Op::Tst && test[0].opcode != Op::Cmn && test[0].opcode != Op::Teq))) ||
            (test.size() == 1 && !mentions(from.instructions.back().uses, hard(apsr)))) continue;
        auto& branch = test.back();
        const auto next = f.layout[n + 1];
        auto targets = tested.successors;
        if (targets.size() != 2 || targets[0] == targets[1] || (next != targets[0] && next != targets[1])) continue;
        if (next == targets[0]) {
            std::get<machine::ImmediateOperand>(branch.operands[0]).value ^= 1;
            std::swap(branch.operands[1], branch.operands[2]);
            std::swap(targets[0], targets[1]);
        }
        from.instructions.pop_back();
        std::ranges::move(test, std::back_inserter(from.instructions));
        from.successors = std::move(targets);
        from.prediction = tested.prediction;
        std::erase(tested.predecessors, from.id);
        for (const auto successor : from.successors) f.blocks[successor.value].predecessors.push_back(from.id);
    }
}

// Copies from other blocks and the block layout can put a test for zero beside
// the operation that formed its value. SUBS with zero sets every flag as the
// comparison does; the other operations tell only zero apart.
class ZeroTests {
public:
    ZeroTests(machine::Function& f, Encoding encoding) : f_(f), encoding_(encoding) {}

    void run() {
        next_.resize(f_.blocks.size());
        for (std::size_t n = 1; n < f_.layout.size(); ++n) next_[f_.layout[n - 1].value] = f_.layout[n];
        for (auto& block : f_.blocks) move_to_predecessors(block);
        for (auto& block : f_.blocks) {
            auto& code = block.instructions;
            for (std::size_t k = 1; k < code.size(); ++k) {
                if (!zero_test(code[k])) continue;
                const auto n = source(code, k, code[k].uses.front());
                if (!n || (!copy(code[*n]) && !reads_zero(code, k + 1))) continue;
                auto& i = code[*n];
                if (copy(i)) {
                    i.opcode = Op::Subs;
                    i.operands.push_back(imm(0));
                } else i.opcode = *flag_setting(i, encoding_);
                i.defs.push_back(flags);
                code.erase(code.begin() + static_cast<std::ptrdiff_t>(k--));
            }
        }
    }

private:
    machine::Function& f_;
    const Encoding encoding_;
    const Register flags = hard(apsr);
    std::vector<std::optional<machine::BlockId>> next_;

    static bool copy(const Instruction& i) {
        return i.opcode == Op::Mov && i.operands.size() == 1 && i.uses.size() == 1;
    }
    static bool zero_test(const Instruction& i) {
        if (i.kind != machine::InstructionKind::Target || i.patch || predicate_condition(i) || i.operands.size() != 2) return false;
        if (i.opcode == Op::Tst) return i.uses.size() == 2 && i.uses[0] == i.uses[1];
        const auto* zero = std::get_if<machine::ImmediateOperand>(&i.operands[1]);
        return i.opcode == Op::Cmp && i.uses.size() == 1 && zero && !zero->value;
    }
    // A coalesced copy can leave its destination on a debug record.
    // That describes a value to the debugger without writing a register.
    static bool defines(const Instruction& i, Register r) {
        return i.opcode != Op::DebugAnchor && mentions(i.defs, r);
    }
    bool neutral(const Instruction& i) const {
        if (i.opcode == Op::DebugAnchor) return true;
        return i.kind == machine::InstructionKind::Target && i.clobbers.empty() &&
               (i.opcode.empty() || i.opcode == Op::Literal || i.opcode == Op::Vliteral ||
                opcode(i.opcode) >= Op::Mov) && !mentions(i.uses, flags) && !mentions(i.defs, flags);
    }
    // The operation that forms `input` and whose flags would stand at `end`.
    std::optional<std::size_t> source(const std::vector<Instruction>& code, std::size_t end, Register input) const {
        while (end && neutral(code[end - 1]) && !defines(code[end - 1], input)) --end;
        if (!end) return {};
        const auto& i = code[end - 1];
        if (!neutral(i) || !straight_line(i) || i.defs.size() != 1 || i.defs[0] != input ||
            (!copy(i) && !flag_setting(i, encoding_))) return {};
        return end - 1;
    }
    bool reads_zero(const std::vector<Instruction>& code, std::size_t n) const {
        for (; n < code.size(); ++n) {
            const auto& i = code[n];
            if (mentions(i.uses, flags)) {
                if (i.kind == machine::InstructionKind::Branch)
                    return reads_zero(f_.blocks[std::get<machine::BlockOperand>(i.operands[0]).target.value].instructions, 0);
                // A branch that predication replaced still states its condition.
                const auto cc = i.opcode == Op::Bcc || i.kind == machine::InstructionKind::ConditionalBranch
                    ? std::optional{static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands[0]).value)}
                    : predicate_condition(i);
                if (!cc || *cc > Ne) return false;
            }
            if (defines(i, flags) && !predicate_condition(i)) break;
        }
        return true;
    }
    // A loop's test stands behind its body. Where all but one of the ways to
    // a test have its flags for free, each brings its own. A predicated arm
    // runs on into the arm behind it, whatever its edge says.
    void move_to_predecessors(machine::Block& block) {
        auto& code = block.instructions;
        std::size_t k = 0;
        while (k < code.size() && neutral(code[k])) ++k;
        if (block.id == f_.entry || block.predecessors.empty() || k + 1 >= code.size() || !zero_test(code[k]) ||
            std::ranges::any_of(f_.labels, [&](const auto& label) { return label.block == block.id; })) return;
        const auto input = code[k].uses.front();
        if (std::ranges::any_of(std::span(code).first(k), [&](const auto& i) { return defines(i, input); })) return;
        const bool zero = reads_zero(code, k + 1);
        unsigned others = 0;
        for (const auto id : block.predecessors) {
            const auto& from = f_.blocks[id.value];
            if (id == block.id || from.cold != block.cold || from.instructions.empty() ||
                from.instructions.back().kind != machine::InstructionKind::Branch ||
                (from.instructions.back().opcode != Op::B && next_[id.value] != block.id)) return;
            const auto n = source(from.instructions, from.instructions.size() - 1, input);
            others += !n || (!zero && !copy(from.instructions[*n]));
        }
        if (others > (block.predecessors.size() > 1)) return;
        const auto test = code[k];
        code.erase(code.begin() + static_cast<std::ptrdiff_t>(k));
        for (const auto id : block.predecessors) {
            auto& from = f_.blocks[id.value].instructions;
            from.back().uses.push_back(flags);
            from.insert(from.end() - 1, test);
        }
    }
};

// Independent jump sites let the predictor distinguish the handlers.
// Count final words, leaving literals and predicated sequences in place.
void duplicate_dispatch(machine::Function& f, const Subtarget& cpu, const CompilerOptions& options) {
    const auto price = [](const Instruction& i) -> std::optional<unsigned> {
        switch (opcode(i.opcode)) {
        case Op::DebugAnchor: return 0;
        case Op::Ldrb: case Op::Ldrh: case Op::Ldr: case Op::Mov: case Op::And:
        case Op::Movw: case Op::Movt: case Op::Lsl: case Op::Add: case Op::AddLsl:
        case Op::Uxtb: case Op::Uxth: case Op::Ubfx: case Op::Sub: case Op::Str: case Op::Strb: case Op::Strh: return 2;
        default: return {};
        }
    };
    const native::DispatchPolicy policy{Op::B, Op::Bx, 0, price};
    native::duplicate_dispatch_paths(f, cpu, options, policy);
}

// A private spill can still occupy its original register when a
// constrained operand needs it again. Keep the store for later uses.
void skip_reloads(machine::Function& f) {
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        for (std::size_t n = 0; n < code.size(); ++n) {
            auto& i = code[n];
            if (i.opcode != Op::Ldr || !i.spill_value || i.defs.size() != 1 || i.uses.size() != 1 ||
                i.uses[0].id != sp || !straight_line(i) || i.operands.size() != 2) continue;
            const auto dst = i.defs[0];
            for (auto k = n; k > 0;) {
                const auto& j = code[--k];
                if (j.opcode == Op::DebugAnchor) continue;
                if (j.opcode == Op::Str && j.spill_value == i.spill_value && j.uses.size() == 2 &&
                    j.uses[0] == dst && j.uses[1].id == sp && j.operands.size() == 3 &&
                    j.operands.back() == i.operands.back() && !j.patch && !j.frame_effect &&
                    j.clobbers.empty() && j.defs.empty()) {
                    restrict_range(f, code, n, n);
                    i = {};
                    break;
                }
                if (!straight_line(j) || j.may_store || mentions(j.defs, dst) || mentions(j.defs, hard(sp))) break;
            }
        }
        std::erase_if(code, [](const auto& i) {
            return i.kind == machine::InstructionKind::Target && i.opcode.empty();
        });
    }
}

// Thumb-1 has only the increment-after form with writeback.
// The address must stay unused until the explicit update.
std::size_t thumb_update(std::span<const Instruction> code, std::size_t from, Register base, unsigned bytes) {
    for (auto k = from; k < code.size(); ++k) {
        const auto& i = code[k];
        if (i.opcode == Op::DebugAnchor) continue;
        if (i.spill_value && !i.frame_effect && !i.patch && i.clobbers.empty() &&
            !mentions(i.defs, base) && !mentions(i.uses, base)) continue;
        if (!straight_line(i)) break;
        if (!mentions(i.defs, base) && !mentions(i.uses, base)) continue;
        if (i.opcode != Op::Adds || i.uses.size() != 1 || i.defs.size() != 2 ||
            i.defs[0] != base || i.uses[0] != base || i.operands.size() != 2) break;
        const auto* step = std::get_if<machine::ImmediateOperand>(&i.operands[1]);
        if (!step || step->value != bytes) break;
        // Unlike ADDS, writeback leaves the condition flags intact.
        // Thumb-1 never carries flags across a block boundary.
        for (const auto& next : code.subspan(k + 1)) {
            if (next.opcode == Op::DebugAnchor) continue;
            if (mentions(next.uses, hard(apsr))) return code.size();
            if (next.opcode == Op::Cmp || next.opcode == Op::Subs || next.opcode == Op::Adds ||
                next.kind == machine::InstructionKind::Branch) break;
            if (!straight_line(next)) return code.size();
        }
        return k;
    }
    return code.size();
}

// A multiple transfer needs aligned words and
// visits registers in increasing address order. A32 LDRD/STRD also need
// an even pair and, before ARMv7, proof of doubleword alignment.
void group_words(machine::Function& f, const Subtarget& cpu, const CompilerOptions& options) {
    const Encoding encoding(cpu);
    const bool size = options.optimize_for != OptimizationGoal::Speed;
    const bool compact = encoding.thumb && !encoding.t16 &&
        (options.optimize_for == OptimizationGoal::Size || options.optimize_for == OptimizationGoal::MinimumSize);
    const auto setup = cpu.schedule().size() < 5 ? 2U : cpu.schedule()[4];
    const bool aligned_sp = f.frame.program && f.frame.program->entry_alignment >= 8;
    std::vector<Register> regs;
    std::vector<std::size_t> members;
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        for (std::size_t n = 0; n + 1 < code.size(); ++n) {
            auto& i = code[n];
            const auto single = i.opcode;
            const bool load = single == Op::Ldr;
            if (!load && i.opcode != Op::Str) continue;
            const auto b = load ? 0U : 1U;
            const auto plain = [&](const Instruction& word) {
                return word.opcode == single && !word.may_be_unaligned && straight_line(word) &&
                       word.uses.size() == b + 1 &&
                       word.operands.size() == b + 2 && std::holds_alternative<machine::ImmediateOperand>(word.operands.back());
            };
            // A scalar writeback can already have claimed the first
            // word. Later offsets then refer to the advanced base.
            std::int64_t advance = 0;
            if (!plain(i)) {
                if (!straight_line(i) || i.may_be_unaligned ||
                    i.uses.size() != b + 1 || i.operands.size() != b + 3 ||
                    i.defs.size() != (load ? 2U : 1U) || i.defs.back() != i.uses[b] ||
                    !std::holds_alternative<machine::ImmediateOperand>(i.operands[b + 1]) ||
                    !std::holds_alternative<machine::ImmediateOperand>(i.operands.back())) continue;
                advance = static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(i.operands.back()).value);
                if (!advance || i.uses[b].id == sp) continue;
            }
            const auto base = i.uses[b];
            const auto data = [load](const Instruction& word) { return load ? word.defs[0] : word.uses[0]; };
            const auto displacement = [b](const Instruction& word) {
                return static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(word.operands[b + 1]).value);
            };
            if ((encoding.t16 && base.id >= 8) || base.id >= pc || data(i).id == base.id || data(i).id == sp || data(i).id >= pc) continue;
            auto offset = displacement(i);
            regs = {data(i)};
            members = {n};
            unsigned blocked = 0;
            bool separated = false;
            std::size_t last = n;
            for (auto k = n + 1; k < code.size(); ++k) {
                const auto& j = code[k];
                if (j.opcode == Op::DebugAnchor) continue;
                if (!plain(j) || j.uses[b] != base) {
                    if (!straight_line(j) || j.may_load || j.may_store || mentions(j.defs, base) ||
                        (encoding.t16 && mentions(j.uses, base))) break;
                    // A hoisted load must not overwrite a live operand. A
                    // store must still see the same value of its source.
                    for (auto r : j.defs) if (r.id < pc) blocked |= 1U << r.id;
                    if (load) for (auto r : j.uses) if (r.id < pc) blocked |= 1U << r.id;
                    separated = true;
                    continue;
                }
                auto reg = data(j);
                if (reg.id >= pc || reg.id == sp || (blocked & (1U << reg.id))) break;
                if ((advance || encoding.t16) && reg.id == base.id) break;
                const auto next = displacement(j) + advance;
                // T32 LDRD/STRD encode the two registers separately.
                // A reversed pair cannot grow into an ordered list.
                const bool pair_order = !advance && compact && regs.size() == 1 && (!load || reg.id != regs.front().id);
                if (next == offset - 4 && (reg.id < regs.front().id || pair_order)) {
                    regs.insert(regs.begin(), reg);
                    offset = next;
                } else if (next == offset + 4 * static_cast<int>(regs.size()) && (reg.id > regs.back().id || pair_order))
                    regs.push_back(reg);
                else break;
                members.push_back(k);
                const auto bytes = 4 * static_cast<int>(regs.size());
                // LDM/STM update by exactly the size of the list. Only
                // IA and DB cover these post- and pre-indexed accesses.
                if (advance && !(advance == bytes && !offset) &&
                    !(advance == -bytes && offset == -bytes)) continue;
                const bool ordered = regs.front().id < regs.back().id;
                const auto update = encoding.t16 && !offset && ordered && regs.back().id < 8
                    ? thumb_update(code, k + 1, base, static_cast<unsigned>(bytes)) : code.size();
                const bool list = update < code.size() || (ordered && encoding.multiple(offset, bytes));
                const bool pair = regs.size() == 2 && cpu.has_feature("v5te") &&
                    (Encoding::v7(cpu) || (base.id == sp && aligned_sp && offset % 8 == 0)) &&
                    encoding.dual(offset, regs[0].id, regs[1].id);
                // Estimate one transfer per word plus startup. Lose
                // independent work between accesses only if it pays.
                if ((list || pair) && (size || setup + separated <= regs.size())) {
                    const bool dual = pair && (!list || base.id == sp);
                    i.opcode = dual ? (load ? Op::Ldrd : Op::Strd) : (load ? Op::Ldm : Op::Stm);
                    i.operands = {register_operand(base), imm(offset)};
                    if (!dual) i.operands.push_back(imm(static_cast<int>(regs.size())));
                    if (load) i.defs = regs;
                    else {
                        i.uses = regs;
                        i.uses.push_back(base);
                    }
                    if (update < code.size()) {
                        i.defs.push_back(base);
                        restrict_range(f, code, n + 1, update);
                        code[update] = {};
                        last = k;
                        break;
                    }
                    if (advance && load) i.defs.push_back(base);
                    last = k;
                    if (advance) break;
                }
                if (!ordered || (load && reg.id == base.id)) break;
            }
            if (last == n) continue;
            restrict_range(f, code, n + 1, last);
            for (auto k : members) if (k > n && k <= last) code[k] = {};
            n = last;
        }
        std::erase_if(code, [](const auto& i) {
            return i.kind == machine::InstructionKind::Target && i.opcode.empty();
        });
    }
}

// From ARMv5, an LDM into PC performs interworking. Keep the typed
// stack transfer of the saved link for CFI, but write PC directly.
void return_from_stack(machine::Function& f, bool t16 = false) {
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        if (code.size() < 2 || code.back().opcode != Op::Return) continue;
        auto& pop = code[code.size() - 2];
        if (!pop.frame_effect || pop.frame_effect->operation != machine::FrameOperation::Restore ||
            pop.frame_effect->transfers.back().reg.id != lr) continue;
        if (t16 && pop.frame_effect->transfers.size() == 1) {
            // The register that the link passes through is the target.
            if (pop.clobbers.size() != 1) continue;
            pop.opcode = Op::Return;
            code.back().operands = {register_operand(pop.clobbers.front())};
            continue;
        }
        // Leave a zero-width CFG terminator. Only the frame word
        // defines registers and consumes space in the literal layout.
        pop.opcode = Op::Return;
        for (auto& r : pop.defs) if (r.id == lr) r = hard(pc);
        code.back().opcode = Op::None;
    }
}

// Each use bounds the distance to the first pool word. Charge wide
// instructions in Thumb state and allow for rounding the PC down and
// the pool up to a word boundary. A pool must precede its next IT.
void place_literals(machine::Function& f, unsigned& label, bool blx, Encoding encoding, bool pic) {
    std::vector<machine::Block*> blocks(f.blocks.size());
    for (auto& block : f.blocks) blocks[block.id.value] = &block;
    const auto width_of = [&](const Instruction& i) -> std::int64_t {
        if (encoding.t16) return thumb1_max_bytes(i, pic);
        if (anchored(opcode(i.opcode))) return address_bytes(opcode(i.opcode), false);
        if (const auto index = native::jump_table_index(i)) {
            const auto& table = f.jump_tables[*index];
            const auto count = static_cast<std::int64_t>(table.entries.size());
            return encoding.thumb ? 6 + 6 * count : (table.bounded ? 12 : 8) + 4 * count;
        }
        if (i.opcode == Op::Blx && !blx) return 8;
        return facts().emits_word(i) ? 4 + (encoding.thumb && predicate_condition(i) ? 2 : 0) : 0;
    };
    // A block whose end does not go on. An island behind it needs no jump,
    // in front of a CFG terminator without a width, as POP into PC leaves it.
    const auto closed = [](std::span<const Instruction> code) {
        if (code.back().kind == machine::InstructionKind::Unreachable) return true;
        if (code.size() > 1 && code.back().opcode.empty()) code = code.first(code.size() - 1);
        const auto& op = code.back();
        return (op.opcode == Op::Return || op.opcode == Op::B || op.opcode == Op::Bx) && !predicate_condition(op);
    };
    // The bytes from the end of each block to the end of the next closed one.
    std::vector<std::int64_t> gaps(f.blocks.size());
    std::int64_t gap = 0;
    for (const auto id : f.layout | std::views::reverse) {
        const auto& block = *blocks[id.value];
        gaps[id.value] = gap;
        if (block.instructions.empty()) continue;
        if (closed(block.instructions)) gap = 0;
        for (const auto& i : block.instructions) gap += width_of(i);
    }
    std::int64_t here = 0, deadline = INT64_MAX;
    struct Entry { machine::Operand value; unsigned id; Op form; unsigned offset; };
    unsigned pool_bytes = 0;
    std::vector<Entry> pool;
    for (auto id : f.layout) {
        auto& block = *blocks[id.value];
        const bool shut = !block.instructions.empty() && closed(block.instructions);
        std::vector<Instruction> words;
        for (auto& i : block.instructions) {
            const auto insert = [&](Op op, std::initializer_list<machine::Operand> operands) -> Instruction& {
                if (words.empty()) {
                    words.reserve(block.instructions.size() + pool.size() + 2);
                    words.insert(words.end(), std::make_move_iterator(block.instructions.data()),
                                 std::make_move_iterator(&i));
                }
                auto& w = words.emplace_back();
                w.opcode = op;
                w.operands = operands;
                w.location = i.location;
                w.debug_continuation = true;
                return w;
            };
            const bool call = i.opcode == Op::Blx && !blx;
            const auto width = width_of(i);
            if (!encoding.t16 && !anchored(opcode(i.opcode)) && native::jump_table_index(i))
                i.opcode = encoding.thumb ? Op::Tbh : Op::PcTable;
            const bool ends = &i == &block.instructions.back();
            const bool last = ends && id == f.layout.back();
            const bool free = ends && shut && here + width <= deadline;
            // A VLDR reaches at most 1020 bytes. Even a new use might
            // already be too far from the end of a pool of core words.
            const bool vfp = i.opcode == Op::Vliteral;
            if (!pool.empty() && (here + width + 4 > deadline || last || (vfp && pool_bytes > 1008) ||
                                  (free && here + width + gaps[id.value] + 8 > deadline))) {
                const auto resume = imm(label++);
                if (free && !i.opcode.empty()) {
                    auto& word = insert(opcode(i.opcode), {});
                    word.operands = i.operands;
                    word.defs = i.defs;
                    word.uses = i.uses;
                    word.clobbers = i.clobbers;
                    i.opcode = Op::None;
                    if (i.kind == machine::InstructionKind::Return) i.uses.clear();
                } else if (!free) insert(Op::B, {resume});
                here += 4;
                for (const auto& e : pool) {
                    if (e.form == Op::Vliteral) {
                        const auto bits = std::get<machine::ImmediateOperand>(e.value).value;
                        insert(Op::PoolWord, {imm(e.id), imm(static_cast<unsigned>(bits))});
                        insert(Op::PoolWord, {imm(label++), imm(bits >> 32)});
                        here += 8;
                        continue;
                    }
                    auto& entry = insert(Op::PoolWord, {imm(e.id), e.value});
                    if (anchored(e.form)) entry.operands.push_back(imm(static_cast<unsigned>(e.form)));
                    here += 4;
                }
                if (!free) insert(Op::Label, {resume});
                pool.clear();
                pool_bytes = 0;
                deadline = INT64_MAX;
            }
            if (i.opcode == Op::Literal || vfp || anchored(opcode(i.opcode))) {
                // An anchored word belongs to exactly one PC, even if
                // another use addresses the same symbol.
                // A single-precision constant can share a word with
                // a core literal. Reach still depends on each reader.
                const auto form = vfp && i.defs[0].mode.bits == 32 ? Op::Literal : opcode(i.opcode);
                auto at = std::ranges::find_if(pool, [&](const Entry& e) {
                    return (i.opcode == Op::Literal || vfp) && e.form == form && e.value == i.operands[0];
                });
                if (at == pool.end()) {
                    pool.push_back({i.operands[0], label++, form, pool_bytes});
                    pool_bytes += form == Op::Vliteral ? 8 : 4;
                    at = pool.end() - 1;
                }
                const auto reach = encoding.t16 || vfp ? 1016 : encoding.thumb ? 4095 : 4103;
                deadline = std::min(deadline, here + reach - at->offset);
                i.operands = {imm(at->id)};
                if (i.opcode == Op::TlsDescriptor) i.operands.push_back(at->value);
            }
            if (call) {
                auto& set = insert(Op::Mov, {register_operand(hard(pc))});
                set.defs = {hard(lr)};
                set.uses = {hard(pc)};
            }
            if (!words.empty()) words.push_back(std::move(i));
            here += width;
        }
        if (!words.empty()) block.instructions.swap(words);
    }
}

// A short two-way choice nested in one arm (for example, a clamp)
// can end up after the loop with a long edge out and two jumps back.
// Keep both tests together and let the last arm fall into the join.
void place_short_choices(machine::Function& f) {
    using machine::InstructionKind;
    if (f.layout.size() < 5 || !f.labels.empty() || f.frame.regional() || !f.frame.components.empty()) return;
    using Id = machine::BlockId;
    std::vector<bool> placed(f.blocks.size());
    const auto small = [](const auto& b) {
        return std::ranges::count_if(b.instructions, [](const auto& i) { return i.opcode != Op::DebugAnchor; }) <= 4;
    };
    const auto arm = [&](Id id, Id join) {
        const auto& b = f.blocks[id.value];
        return !placed[id.value] && b.predecessors.size() == 1 && b.successors.size() == 1 && b.successors.front() == join &&
               !b.instructions.empty() && b.instructions.back().kind == InstructionKind::Branch &&
               small(b);
    };
    std::vector<Id> order;
    order.reserve(f.layout.size());
    for (std::size_t n = 0; n < f.layout.size(); ++n) {
        const auto id = f.layout[n];
        if (placed[id.value]) continue;
        order.push_back(id);
        placed[id.value] = true;
        const auto& head = f.blocks[id.value];
        if (n + 2 >= f.layout.size() || head.successors.size() != 2 || head.instructions.empty() ||
            head.instructions.back().kind != InstructionKind::ConditionalBranch) continue;
        const auto first = f.layout[n + 1], join = f.layout[n + 2];
        if (placed[join.value] || !arm(first, join) || std::ranges::find(head.successors, first) == head.successors.end()) continue;
        const auto other = head.successors[0] == first ? head.successors[1] : head.successors[0];
        const auto& test = f.blocks[other.value];
        if (placed[other.value] || test.cold != head.cold || test.predecessors.size() != 1 || test.successors.size() != 2 ||
            test.instructions.empty() || !small(test) ||
            test.instructions.back().kind != InstructionKind::ConditionalBranch) continue;
        auto left = test.successors[0], right = test.successors[1];
        if (left == join) std::swap(left, right);
        if (left == right || !arm(left, join) || (right != join && !arm(right, join))) continue;
        order.insert(order.end(), {other, left, first});
        placed[other.value] = placed[left.value] = placed[first.value] = true;
        if (right != join) {
            order.push_back(right);
            placed[right.value] = true;
        }
        ++n;
    }
    if (order.size() == f.layout.size()) f.layout.swap(order);
}

// LDMIA and STMIA of a single word advance their base past it. A walk over
// consecutive words needs no step of its own in Thumb-1 then.
void walk_words(machine::Function& f) {
    std::vector<std::size_t> words;
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        for (std::size_t n = 0; n < code.size(); ++n) {
            const auto& step = code[n];
            if ((step.opcode != Op::Add && step.opcode != Op::Adds) || !straight_line(step) || step.uses.size() != 1 ||
                step.defs.front() != step.uses.front() || step.operands.size() != 2) continue;
            const auto base = step.uses.front();
            const auto* bytes = std::get_if<machine::ImmediateOperand>(&step.operands[1]);
            if (base.id >= 8 || !bytes || !bytes->value || bytes->value % 4) continue;
            // The writeback sets no flags for an addition with carry.
            const auto reader = std::find_if(code.begin() + static_cast<std::ptrdiff_t>(n) + 1, code.end(), [](const auto& i) {
                return mentions(i.uses, hard(apsr)) || mentions(i.defs, hard(apsr));
            });
            if (reader != code.end() && mentions(reader->uses, hard(apsr))) continue;
            auto left = bytes->value;
            words.clear();
            for (auto k = n; left && k--;) {
                const auto& i = code[k];
                if (i.opcode == Op::DebugAnchor) continue;
                if (!straight_line(i)) break;
                if (!mentions(i.defs, base) && !mentions(i.uses, base)) continue;
                const auto at = i.opcode == Op::Ldr ? 0U : 1U;
                if ((at && i.opcode != Op::Str) || i.may_be_unaligned || i.uses.size() != at + 1 ||
                    i.operands.size() != at + 2 || i.uses[at] != base) break;
                const auto data = at ? i.uses.front() : i.defs.front();
                const auto* offset = std::get_if<machine::ImmediateOperand>(&i.operands.back());
                if (data.id >= 8 || data == base || !offset || offset->value + 4 != left) break;
                left -= 4;
                words.push_back(k);
            }
            if (left) continue;
            restrict_range(f, code, words.back(), n);
            for (const auto k : words) {
                auto& i = code[k];
                i.opcode = i.opcode == Op::Ldr ? Op::Ldm : Op::Stm;
                i.operands = {register_operand(base), imm(0), imm(1)};
                i.defs.push_back(base);
            }
            code[n] = {};
        }
        std::erase_if(code, [](const auto& i) {
            return i.kind == machine::InstructionKind::Target && i.opcode.empty();
        });
    }
}

// All arithmetic on low registers sets the flags in Thumb-1. What the branch
// compares with zero moves behind the other operations of its block, where
// its flags are the last ones and replace the comparison.
void sink_tested(machine::Function& f) {
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        if (code.empty() || code.back().kind != machine::InstructionKind::ConditionalBranch) continue;
        auto test = code.size() - 1;
        while (test && code[test - 1].opcode == Op::DebugAnchor) --test;
        if (test < 2) continue;
        const auto& cmp = code[--test];
        if (cmp.opcode != Op::Cmp || cmp.uses.size() != 1 || cmp.patch) continue;
        const auto* zero = std::get_if<machine::ImmediateOperand>(&cmp.operands[1]);
        if (!zero || zero->value) continue;
        const auto tested = cmp.uses.front();
        unsigned written = 0;
        bool arithmetic = false;
        for (auto k = test; k--;) {
            const auto& i = code[k];
            if (i.opcode == Op::DebugAnchor) continue;
            if (!straight_line(i)) break;
            if (!mentions(i.defs, tested)) {
                if (mentions(i.uses, tested) || mentions(i.uses, hard(apsr))) break;
                for (const auto r : i.defs) written |= 1U << r.id % 32;
                arithmetic |= !i.may_load && !i.may_store;
                continue;
            }
            const auto op = opcode(i.opcode);
            if (arithmetic && i.defs.front() == tested && !i.uses.empty() &&
                (op == Op::Add || op == Op::Adds || op == Op::Sub || op == Op::Subs || op == Op::Lsl || op == Op::Lsls ||
                 op == Op::Lsr || op == Op::Lsrs || op == Op::Asr || op == Op::Asrs || op == Op::And || op == Op::Ands ||
                 op == Op::Orr || op == Op::Orrs || op == Op::Eor || op == Op::Eors) &&
                std::ranges::all_of(i.uses, [&](auto r) { return r.id < 8 && !(written & (1U << r.id)); })) {
                restrict_range(f, code, k, test);
                const auto at = code.begin() + static_cast<std::ptrdiff_t>(k);
                std::rotate(at, at + 1, code.begin() + static_cast<std::ptrdiff_t>(test));
            }
            break;
        }
    }
}

} // namespace

void final_words(machine::Function& f, const Subtarget& cpu, const CompilerOptions& options,
                 Diagnostics& diagnostics, bool naked) {
    const Encoding encoding(cpu);
    const unsigned temp = encoding.t16 ? thumb_scratch(cpu, options) : ip;
    const bool compact = encoding.thumb &&
        (options.optimize_for == OptimizationGoal::Size || options.optimize_for == OptimizationGoal::MinimumSize);
    Words words(f, options.debug_info.has_value(), diagnostics, encoding, temp,
                options.optimize_for == OptimizationGoal::Speed, !encoding.t16 && cpu.has_feature("v5te"),
                Encoding::single_only(cpu), compact && !encoding.t16);
    if (options.peephole2 && options.register_allocation && encoding.vfp(cpu) &&
        (options.optimize_for == OptimizationGoal::Speed || options.optimize_for == OptimizationGoal::Size ||
         options.optimize_for == OptimizationGoal::MinimumSize))
        floating_transfers(f, encoding);
    if (cpu.has_feature("vfpv3")) group_lanes(f, cpu.has_feature("neon"));
    const bool saved_link = encoding.t16 && thumb_link_branches(f, cpu, options);
    const bool reorder = !naked && options.reorder_blocks && options.register_allocation;
    if (reorder) place_short_choices(f);
    words.run();
    if (encoding.t16) {
        if (options.peephole2 && options.register_allocation) {
            skip_reloads(f);
            group_words(f, cpu, options);
            walk_words(f);
            if (options.compare_branch_fusion) {
                // Flags never cross a block boundary here: a loop's test
                // has to stand in the block that ends its body.
                if (reorder && options.optimize_for == OptimizationGoal::Speed && !f.frame.regional() &&
                    f.frame.components.empty()) {
                    copy_tests(f);
                    (void)native::merge_linear_blocks(f, [](const auto&) { return false; }, [&](auto id) {
                        return std::ranges::any_of(f.labels, [&](const auto& label) { return label.block == id; });
                    });
                }
                sink_tested(f);
            }
        }
        return_from_stack(f, true);
        thumb1_words(f, words.next_label, cpu, options, diagnostics);
        place_literals(f, words.next_label, true, encoding, options.position_independent);
        thumb1_branches(f, temp, options.position_independent, saved_link, compact || reorder);
        return;
    }
    if (Encoding::v7(cpu) && options.machine_combine) constants(f, compact);
    if (options.peephole2 && options.register_allocation) {
        if (cpu.has_feature("neon")) stream_updates(f);
        fold_updates(f, encoding);
        group_words(f, cpu, options);
        if (encoding.vfp(cpu) && !Encoding::single_only(cpu)) pair_floating_words(f);
    }
    duplicate_dispatch(f, cpu, options);
    const bool hardware = native::interfaces::abi_model(f.abi, cpu.target())->interrupt_return != InterruptReturn::Ordinary;
    if (!hardware) predicate_arms(f, cpu, options);
    if (reorder && options.optimize_for == OptimizationGoal::Speed)
        copy_tests(f);
    if (options.peephole2 && options.compare_branch_fusion && options.register_allocation && !naked)
        ZeroTests(f, encoding).run();
    if (!naked && options.optimize_for == OptimizationGoal::Speed && options.schedule_insns2 && options.register_allocation)
        schedule_words(f, cpu, options.rename_registers);
    if (!hardware && options.peephole2 && cpu.has_feature("v5te")) return_from_stack(f);
    place_literals(f, words.next_label, cpu.has_feature("v5te"), encoding, options.position_independent);
    if (encoding.thumb) {
        thumb_branches(f, options);
        if (options.peephole2) narrow_words(f);
    }
}

} // namespace cross::arm
