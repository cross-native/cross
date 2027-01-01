// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/riscv/emission.hpp"
#include "target/riscv/floating.hpp"

#include "backend/native/function_emitter.hpp"
#include "backend/native/tls.hpp"
#include "target/riscv/machine.hpp"

#include <algorithm>
#include <bit>
#include <charconv>

namespace cross::riscv {
namespace {

class Emitter final : public native::FunctionEmitter {
public:
    using FunctionEmitter::FunctionEmitter;

private:
    unsigned anchor_{};
    InterruptReturn interrupt_{};
    bool save_link_{}, save_fcsr_{};
    void begin_function(const machine::Function& f) override {
        anchor_ = 0;
        interrupt_ = native::interfaces::abi_model(f.abi, subtarget_.target())->interrupt_return;
        save_fcsr_ = interrupt_ != InterruptReturn::Ordinary && subtarget_.has_feature("f") &&
            std::ranges::any_of(f.callee_saved_registers, [](auto r) { return r.value >= 32; });
        save_link_ = interrupt_ != InterruptReturn::Ordinary && (save_fcsr_ || f.expansion_registers);
    }

    void emit_entry() override {
        if (interrupt_ == InterruptReturn::Ordinary) return;
        if (cfi_) out_ << ".cfi_signal_frame\n";
        if (!save_link_) return;
        // Keep the scratch and floating status above the regular frame.
        // Its size can exceed the reach of a load or store.
        line("addi sp,sp,-16", false);
        if (cfi_) {
            auto state = cfi_state_;
            state.cfa_offset = state.stack_offset = 16;
            cfi_frame_.transition(out_, cfi_state_, state);
        }
        line(facts_.word_bits == 64 ? "sd ra,0(sp)" : "sw ra,0(sp)", false);
        if (cfi_) {
            auto state = cfi_state_;
            state.saves.emplace_back(ra, -16);
            cfi_frame_.transition(out_, cfi_state_, state);
        }
        if (save_fcsr_) {
            line("csrrs ra,fcsr,zero", false);
            line("sw ra,8(sp)", false);
            line(facts_.word_bits == 64 ? "ld ra,0(sp)" : "lw ra,0(sp)", false);
        }
    }
    void interrupt_return() {
        if (save_link_) {
            if (save_fcsr_) {
                line("lw ra,8(sp)", false);
                line("csrrw zero,fcsr,ra", false);
            }
            line(facts_.word_bits == 64 ? "ld ra,0(sp)" : "lw ra,0(sp)", false);
            line("addi sp,sp,16", false);
            if (cfi_) cfi_frame_.transition(out_, cfi_state_, cfi_frame_.entry());
        }
        line(interrupt_ == InterruptReturn::Mret ? "mret" : "sret");
    }
    void begin_endings(const machine::Function&, unsigned) override {}

    native::DenseSet reserved_units(const machine::Function& f) const override {
        const auto* abi = native::interfaces::abi_model(f.abi, subtarget_.target());
        return registers(subtarget_, options_, *abi).reserved;
    }
    native::DenseSet written_units(std::string_view text) override {
        native::DenseSet writes(64);
        const auto space = text.find(' ');
        const auto name = text.substr(0, space);
        if (name == "jalr" && text.starts_with("jalr t0,")) writes.insert(5);
        else if (name == "call" || name == "jalr") writes.insert(ra);
        else if (name == "tail") writes.insert(6);
        else if (space != text.npos && name != "sb" && name != "sh" && name != "sw" && name != "sd" &&
                 name != "fsw" && name != "fsd" &&
                 name != "beq" && name != "bne" && name != "blt" && name != "bge" && name != "bltu" &&
                 name != "bgeu" && name != "jr" && name != "j") {
            const auto dest = text.substr(space + 1, text.find(',') - space - 1);
            if (auto id = unit(dest)) writes.insert(*id);
        }
        return writes;
    }
    std::string operand(const machine::Operand& arg) {
        if (std::holds_alternative<machine::LiteralPoolOperand>(arg)) return literal(arg);
        if (auto r = std::get_if<machine::RegisterOperand>(&arg)) return reg_name(r->value.id);
        if (auto n = std::get_if<machine::ImmediateOperand>(&arg)) return std::to_string(std::int64_t(n->value));
        return branch_target(arg);
    }
    void address(const std::string& to, const std::string& target) {
        if (options_.position_independent || options_.code_model == CodeModel::Medium) {
            const auto label = local_label(++anchor_);
            out_ << label << ":\n";
            line("auipc " + to + ",%pcrel_hi(" + target + ")");
            line("addi " + to + "," + to + ",%pcrel_lo(" + label + ")");
        } else {
            line("lui " + to + ",%hi(" + target + ")");
            line("addi " + to + "," + to + ",%lo(" + target + ")");
        }
    }
    std::string label() { return local_label(++anchor_); }
    void place(const std::string& name) { out_ << name << ":\n"; }

    void software(const Instruction& i) {
        const auto x = reg_name(i.uses[0].id), y = reg_name(i.uses[1].id);
        const auto q = reg_name(i.defs[0].id), r = reg_name(i.defs[1].id);
        const auto n = reg_name(i.defs[2].id), bit = reg_name(i.defs[3].id);
        arithmetic(i.opcode == Opcode::SoftMultiply, x, y, q, r, n, bit);
    }
    void arithmetic(bool multiply, const std::string& x, const std::string& y,
                    const std::string& q, const std::string& r, const std::string& n,
                    const std::string& bit) {
        const auto loop = label(), skip = label();
        if (multiply) {
            line("li " + q + ",0");
            line("mv " + r + "," + x);
            line("mv " + n + "," + y);
            place(loop);
            line("andi " + bit + "," + n + ",1");
            line("beq " + bit + ",zero," + skip);
            line("add " + q + "," + q + "," + r);
            place(skip);
            line("slli " + r + "," + r + ",1");
            line("srli " + n + "," + n + ",1");
        } else {
            // After k steps the remainder has at most k bits.
            if (q != x) line("mv " + q + "," + x);
            line("li " + r + ",0");
            line("li " + n + "," + std::to_string(facts_.word_bits));
            place(loop);
            line("srli " + bit + "," + q + "," + std::to_string(facts_.word_bits - 1));
            line("slli " + q + "," + q + ",1");
            line("slli " + r + "," + r + ",1");
            line("or " + r + "," + r + "," + bit);
            line("bltu " + r + "," + y + "," + skip);
            line("sub " + r + "," + r + "," + y);
            line("addi " + q + "," + q + ",1");
            place(skip);
            line("addi " + n + "," + n + ",-1");
        }
        line("bne " + n + ",zero," + loop);
    }
    void allocation(const Instruction& i) {
        const auto& frame = function_->frame;
        const auto alignment = std::max({frame.program->entry_alignment, frame.outgoing_argument_alignment,
                                         static_cast<unsigned>(immediate_at(i, 2))});
        const auto amount = reg_name(i.uses[0].id);
        const auto to = reg_name(i.defs[0].id);
        const auto a = reg_name(i.clobbers[1].id), b = reg_name(i.clobbers[2].id);
        const auto guard = [&](const std::string& x, const std::string& y) {
            const auto ok = label();
            line("bgeu " + x + "," + y + "," + ok);
            line("ebreak");
            place(ok);
        };
        // The outgoing area moves with SP. Give the new object the
        // requested alignment above it and check both subtractions.
        line("sub " + a + ",sp," + amount);
        guard("sp", a);
        const auto shift = std::to_string(std::countr_zero(alignment));
        line("srli " + a + "," + a + "," + shift);
        line("slli " + a + "," + a + "," + shift);
        const auto outgoing = frame.outgoing_argument_size;
        if (outgoing) {
            line("li " + b + "," + std::to_string((outgoing + alignment - 1) & -alignment));
            guard(a, b);
            line("sub sp," + a + "," + b);
        } else line("mv sp," + a);
        line("mv " + to + "," + a);
    }
    std::string fence_operand(std::uint64_t mask) const {
        // Prefer the standard spelling when a derived CPU adds an alias.
        const auto& tables = subtarget_.operand_names();
        for (auto table = tables.rbegin(); table != tables.rend(); ++table) {
            std::string_view best;
            for (const auto& [key, value] : **table) {
                if (value != mask || !key.starts_with("fence.")) continue;
                const auto name = std::string_view(key).substr(6);
                if ((best.empty() || name < best) && subtarget_.operand_value("fence", name) == mask)
                    best = name;
            }
            if (!best.empty()) return std::string(best);
        }
        return std::to_string(mask);
    }

    void atomic(const Instruction& i) {
        using A = mir::AtomicOperation;
        using B = mir::BinaryOperation;
        const auto op = static_cast<A>(immediate_at(i, 0));
        const auto bits = static_cast<unsigned>(immediate_at(i, 1));
        const auto binary = static_cast<B>(immediate_at(i, 2));
        const bool cas = op == A::CompareExchange;
        const auto dest = reg_name(i.defs[0].id);
        const auto address = "(" + reg_name(i.uses[0].id) + ")";
        const auto rhs = reg_name(i.uses[cas ? 2 : 1].id);
        const std::string width = bits == 64 ? ".d" : ".w";
        if (i.defs.size() == 1) {
            const std::string name = op == A::Exchange ? "amoswap" : op == A::FetchAnd ? "amoand" :
                op == A::FetchOr ? "amoor" : op == A::FetchXor ? "amoxor" : "amoadd";
            line(name + width + ".aqrl " + dest + "," + rhs + "," + address);
            return;
        }
        const auto old = reg_name(i.defs[1].id), next = reg_name(i.defs[2].id), status = reg_name(i.defs[3].id);
        const auto loop = label(), failed = label(), done = label();
        const auto amount = std::to_string(facts_.word_bits - bits);
        const auto lane = bits < 32 ? reg_name(i.uses[cas ? 3 : 2].id) : "";
        const auto extend = [&](const std::string& r, bool sign) {
            line("slli " + r + "," + r + "," + amount);
            line((sign ? "srai " : "srli ") + r + "," + r + "," + amount);
        };
        place(loop);
        line((bits == 64 ? "ld " : "lw ") + old + ",0" + address);
        if (bits < 32) line("srl " + dest + "," + old + "," + lane);
        else line("mv " + dest + "," + old);
        if (bits < 32 || (op == A::FetchUpdate && bits < facts_.word_bits))
            extend(dest, !cas && op == A::FetchUpdate && (binary == B::SignedDivide ||
                   binary == B::SignedRemainder || binary == B::ShiftRightArithmetic));
        if (cas) line("bne " + dest + "," + reg_name(i.uses.back().id) + "," + failed);
        if (cas || op == A::Exchange) line("mv " + next + "," + rhs);
        else if (i.defs.size() == 6) {
            const bool sign = binary == B::SignedDivide || binary == B::SignedRemainder;
            const auto bit = reg_name(i.defs[5].id);
            const auto shift = std::to_string(facts_.word_bits - 1);
            if (sign) {
                line("srai " + bit + "," + dest + "," + shift);
                line("xor " + next + "," + dest + "," + bit);
                line("sub " + next + "," + next + "," + bit);
            }
            arithmetic(binary == B::Multiply, sign ? next : dest, rhs, next, status, reg_name(i.defs[4].id), bit);
            const bool remainder = binary == B::SignedRemainder || binary == B::UnsignedRemainder;
            if (sign) {
                if (!remainder) line("xor " + bit + "," + dest + "," + reg_name(i.uses.back().id));
                line("srai " + bit + "," + (remainder ? dest : bit) + "," + shift);
                line("xor " + next + "," + (remainder ? status : next) + "," + bit);
                line("sub " + next + "," + next + "," + bit);
            } else if (remainder) line("mv " + next + "," + status);
        } else {
            const std::string name = op == A::FetchAnd ? "and" : op == A::FetchOr ? "or" :
                op == A::FetchXor ? "xor" : op != A::FetchUpdate ? "add" :
                binary == B::Multiply ? "mul" : binary == B::SignedDivide ? "div" :
                binary == B::UnsignedDivide ? "divu" : binary == B::SignedRemainder ? "rem" :
                binary == B::UnsignedRemainder ? "remu" : binary == B::ShiftLeft ? "sll" :
                binary == B::ShiftRightArithmetic ? "sra" : "srl";
            line(name + " " + next + "," + dest + "," + rhs);
        }
        if (bits < 32) {
            line("xor " + next + "," + next + "," + dest);
            extend(next, false);
            line("sll " + next + "," + next + "," + lane);
            line("xor " + next + "," + next + "," + old);
        }
        // Compute even multiply and divide before LR. Retry if any
        // byte in the containing word changed in the meantime.
        line("lr" + width + ".aq " + status + "," + address);
        line("bne " + status + "," + old + "," + loop);
        line("sc" + width + ".rl " + status + "," + next + "," + address);
        line("bne " + status + ",zero," + loop);
        if (bits == 32 && facts_.word_bits == 64 && op == A::FetchUpdate)
            line("addiw " + dest + "," + dest + ",0");
        if (cas) {
            line("li " + dest + ",1");
            line("j " + done);
            place(failed);
            line(std::string(mnemonic(access(false, bits / 8))) + " " + dest + ",0(" + reg_name(i.uses[1].id) + ")");
            line("li " + dest + ",0");
            place(done);
        }
    }
    void emit_target(const Instruction& i) override {
        const auto op = decode(i.opcode);
        std::string text(mnemonic(i.opcode));
        const auto arg = [&](unsigned n) { return operand(i.operands[n]); };
        const auto dest = [&] { return reg_name(i.defs.front().id); };
        switch (op) {
        case Opcode::None: case Opcode::DebugAnchor: case Opcode::DebugExit: return;
        case Opcode::Label: out_ << branch_target(i.operands[0]) << ":\n"; return;
        case Opcode::StackAllocate: allocation(i); return;
        case Opcode::SoftMultiply: case Opcode::SoftDivide: software(i); return;
        case Opcode::Fence: {
            const auto rw = fence_operand(3);
            line("fence " + rw + "," + rw);
            return;
        }
        case Opcode::Atomic: atomic(i); return;
        case Opcode::FloatSelect: {
            const auto done = label();
            const std::string move = i.defs.front().mode.bits == 32 ? "fmv.s " : "fmv.d ";
            if (dest() == arg(1)) {
                line("bne " + arg(0) + ",zero," + done);
                line(move + dest() + "," + arg(2));
            } else {
                if (dest() != arg(2)) line(move + dest() + "," + arg(2));
                line("beq " + arg(0) + ",zero," + done);
                line(move + dest() + "," + arg(1));
            }
            place(done);
            return;
        }
        case Opcode::FliS: case Opcode::FliD: {
            const auto index = static_cast<unsigned>(immediate_at(i, 0));
            char buffer[32];
            const auto result = std::to_chars(buffer, buffer + sizeof(buffer), fli_values[index]);
            const auto value = index == 1 ? "min" : index == 30 ? "inf" : index == 31 ? "nan" :
                               std::string(buffer, result.ptr);
            line(text + " " + dest() + "," + value);
            return;
        }
        case Opcode::Constant: line("li " + dest() + "," + arg(0)); return;
        case Opcode::Address: address(dest(), arg(0)); return;
        case Opcode::High: line("lui " + dest() + ",%hi(" + arg(0) + ")"); return;
        case Opcode::Low: line("addi " + dest() + "," + arg(0) + ",%lo(" + arg(1) + ")"); return;
        case Opcode::LocalTLS:
            line("lui " + dest() + ",%tprel_hi(" + arg(0) + ")");
            line("add " + dest() + "," + dest() + ",tp,%tprel_add(" + arg(0) + ")");
            line("addi " + dest() + "," + dest() + ",%tprel_lo(" + arg(0) + ")");
            return;
        case Opcode::DescriptorTLS: {
            const auto anchor = label();
            place(anchor);
            const auto& object = hir_.object(*std::get<machine::SymbolOperand>(i.operands[0]).object);
            const auto name = native::needs_local_tls_alias(object, options_) ? native::local_tls_alias(object) : arg(0);
            line("auipc a0,%tlsdesc_hi(" + name + ")");
            line((facts_.word_bits == 64 ? "ld a1," : "lw a1,") + std::string("%tlsdesc_load_lo(") + anchor + ")(a0)");
            line("addi a0,a0,%tlsdesc_add_lo(" + anchor + ")");
            line("jalr t0,a1,%tlsdesc_call(" + anchor + ")");
            return;
        }
        case Opcode::GotAddress:
        case Opcode::InitialTLS: {
            const auto anchor = label();
            place(anchor);
            const auto reloc = op == Opcode::GotAddress ? "%got_pcrel_hi(" : "%tls_ie_pcrel_hi(";
            line("auipc " + dest() + "," + reloc + arg(0) + ")");
            line((facts_.word_bits == 64 ? "ld " : "lw ") + dest() + ",%pcrel_lo(" + anchor + ")(" + dest() + ")");
            if (op == Opcode::InitialTLS) line("add " + dest() + "," + dest() + ",tp");
            return;
        }
        case Opcode::Branch: {
            static constexpr const char* names[] = {"beq", "bne", "blt", "bge", "bltu", "bgeu"};
            line(std::string(names[immediate_at(i, 0)]) + " " + arg(1) + "," + arg(2) + "," + arg(3));
            return;
        }
        case Opcode::J:
            if (std::ranges::find(i.clobbers, 6U, &machine::Register::id) != i.clobbers.end()) text = "tail";
            line(text + " " + branch_target(i.operands[0]));
            return;
        case Opcode::Jr: case Opcode::Call: case Opcode::Jalr: line(text + " " + arg(0)); return;
        case Opcode::Ret:
            if (interrupt_ != InterruptReturn::Ordinary) return interrupt_return();
            line(text);
            return;
        case Opcode::Trap: case Opcode::Nop: line(text); return;
        case Opcode::PatchLoad:
            line(std::string(mnemonic(access(true, i.patch->field_bits / 8))) + " " + dest() + ",0(" + arg(0) + ")");
            patch_cells_.try_emplace(i.patch->identity, &i);
            return;
        case Opcode::Builtin: {
            const auto& form = instruction_form(subtarget_.target(), {static_cast<unsigned>(immediate_at(i, 0))});
            text = form.assembly_mnemonic;
            for (unsigned n = 1; n < i.operands.size(); ++n) {
                text += n == 1 ? " " : ",";
                text += form.assembly_mnemonic == "fence"
                    ? fence_operand(std::get<machine::ImmediateOperand>(i.operands[n]).value) : arg(n);
            }
            line(text, false);
            return;
        }
        default: break;
        }
        if (memory(op)) {
            const unsigned n = i.may_store ? 1 : 0;
            const auto offset = std::holds_alternative<machine::SymbolOperand>(i.operands[n + 1]) ?
                "%lo(" + arg(n + 1) + ")" : arg(n + 1);
            line(text + " " + (n ? arg(0) : dest()) + "," + offset + "(" + arg(n) + ")");
        } else {
            text += " " + dest();
            for (const auto& a : i.operands) text += "," + operand(a);
            switch (op) {
            case Opcode::FcvtWS: case Opcode::FcvtWuS: case Opcode::FcvtLS: case Opcode::FcvtLuS:
            case Opcode::FcvtWD: case Opcode::FcvtWuD: case Opcode::FcvtLD: case Opcode::FcvtLuD:
                text += ",rtz";
                break;
            case Opcode::FaddS: case Opcode::FsubS: case Opcode::FmulS: case Opcode::FdivS: case Opcode::FsqrtS:
            case Opcode::FaddD: case Opcode::FsubD: case Opcode::FmulD: case Opcode::FdivD: case Opcode::FsqrtD:
            case Opcode::FmaddS: case Opcode::FmsubS: case Opcode::FnmsubS:
            case Opcode::FmaddD: case Opcode::FmsubD: case Opcode::FnmsubD:
            case Opcode::FcvtSW: case Opcode::FcvtSWu: case Opcode::FcvtSL: case Opcode::FcvtSLu:
            case Opcode::FcvtDL: case Opcode::FcvtDLu: case Opcode::FcvtSD:
                text += ",rne";
                break;
            default: break;
            }
            line(text);
        }
    }
    void emit_frame_words(const Instruction& i) override {
        using F = machine::FrameOperation;
        const auto& e = *i.frame_effect;
        auto r = reg_name(e.base.id);
        if (e.update != machine::FrameUpdate::None) {
            std::string list = "{ra";
            if (e.transfers.size() >= 2) list += ",s0";
            if (e.transfers.size() >= 3) list += "-" + reg_name(e.transfers.back().reg.id);
            const auto op = e.operation == F::Save ? "cm.push " : i.opcode == Opcode::PopRet ? "cm.popret " : "cm.pop ";
            line(op + list + "}," + std::to_string(e.stack_delta));
        } else if (e.operation == F::CopyBase) {
            line("mv " + reg_name(e.destination->id) + "," + r);
        } else if (e.operation == F::AdjustStack) {
            const auto delta = std::to_string(e.stack_delta);
            if (fits(e.stack_delta)) line("addi " + r + "," + r + "," + delta);
            else {
                const auto tmp = reg_name(i.clobbers.front().id);
                line("li " + tmp + "," + delta);
                line("add " + r + "," + r + "," + tmp);
            }
        } else {
            const auto& t = e.transfers.front();
            auto offset = t.offset;
            if (!fits(offset)) {
                const auto tmp = reg_name(i.clobbers.front().id);
                const auto high = frame_bias(offset);
                if (fits(high)) line("addi " + tmp + "," + r + "," + std::to_string(high));
                else {
                    line("li " + tmp + "," + std::to_string(high));
                    line("add " + tmp + "," + r + "," + tmp);
                }
                r = tmp;
                offset = static_cast<int>(offset - high);
            }
            const auto op = t.reg.id >= 32 ? fp_access(e.operation == F::Restore, t.reg.mode.bits / 8) :
                                             access(e.operation == F::Restore, t.reg.mode.bits / 8);
            line(std::string(mnemonic(op)) + " " + reg_name(t.reg.id) + "," + std::to_string(offset) + "(" + r + ")");
        }
    }
    std::optional<Place> slot_place(const machine::Function& f, const machine::StackSlot& s) const override {
        if (!s.frame_offset || (f.frame.program->target_stack_effects && s.kind != machine::StackSlotKind::IncomingArgument))
            return {};
        return Place{slot_base(f, s), *s.frame_offset};
    }
    Place frame_base(const machine::Function& f) const override {
        return {f.frame.has_frame_pointer ? base(f) : sp, f.frame.program->stack_size};
    }
    std::string local_label(std::uint64_t id) const override { return own_label("local." + std::to_string(id)); }
    void emit_jump_table(const machine::Function& f, std::size_t index) override {
        const bool relative = relative_tables(facts_.word_bits, options_);
        const bool wide = facts_.word_bits == 64 && !relative;
        const auto table = table_label(hir_, f, index);
        out_ << ".p2align " << (wide ? 3 : 2) << "\n" << table << ":\n";
        for (auto id : f.jump_tables[index].entries) {
            out_ << (wide ? "\t.quad " : "\t.long ") << block_label(id);
            if (relative) out_ << '-' << table;
            out_ << '\n';
        }
    }
};

} // namespace

mir::ManagedAssembly emit_assembly(const machine::Module& module, const hir::Module& hir_module,
                                   const Subtarget& cpu, const CompilerOptions& options,
                                   Diagnostics& diagnostics, native::DebugInfo* debug) {
    return Emitter::run(module, cpu, [&](const Subtarget& selected) {
        return Emitter(hir_module, selected, options, diagnostics, debug, facts(hir_module.address_bits, selected.has_feature("e")));
    });
}

} // namespace cross::riscv
