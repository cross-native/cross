// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/riscv/emission.hpp"

#include "backend/native/function_emitter.hpp"
#include "target/riscv/machine.hpp"

namespace cross::riscv {
namespace {

class Emitter final : public native::FunctionEmitter {
public:
    using FunctionEmitter::FunctionEmitter;

private:
    unsigned anchor_{};
    void begin_endings(const machine::Function&, unsigned) override {}

    native::DenseSet reserved_units(const machine::Function& f) const override {
        const auto* abi = native::interfaces::abi_model(f.abi, subtarget_.target());
        return registers(subtarget_, options_, *abi).reserved;
    }
    native::DenseSet written_units(std::string_view text) override {
        native::DenseSet writes(64);
        const auto space = text.find(' ');
        const auto name = text.substr(0, space);
        if (name == "call" || name == "jalr") writes.insert(ra);
        else if (name == "tail") writes.insert(6);
        else if (space != text.npos && name != "sb" && name != "sh" && name != "sw" && name != "sd" &&
                 name != "beq" && name != "bne" && name != "blt" && name != "bge" && name != "bltu" &&
                 name != "bgeu" && name != "jr" && name != "j") {
            const auto dest = text.substr(space + 1, text.find(',') - space - 1);
            if (auto id = unit(dest)) writes.insert(*id);
        }
        return writes;
    }
    std::string operand(const machine::Operand& arg) {
        if (auto r = std::get_if<machine::RegisterOperand>(&arg)) return reg_name(r->value.id);
        if (auto n = std::get_if<machine::ImmediateOperand>(&arg)) return std::to_string(std::int64_t(n->value));
        return branch_target(arg);
    }
    void address(const std::string& to, const std::string& target) {
        if (options_.code_model == CodeModel::Medium) {
            const auto label = local_label(++anchor_);
            out_ << label << ":\n";
            line("auipc " + to + ",%pcrel_hi(" + target + ")");
            line("addi " + to + "," + to + ",%pcrel_lo(" + label + ")");
        } else {
            line("lui " + to + ",%hi(" + target + ")");
            line("addi " + to + "," + to + ",%lo(" + target + ")");
        }
    }
    void emit_target(const Instruction& i) override {
        const auto op = decode(i.opcode);
        std::string text(mnemonic(i.opcode));
        const auto arg = [&](unsigned n) { return operand(i.operands[n]); };
        const auto dest = [&] { return reg_name(i.defs.front().id); };
        switch (op) {
        case Opcode::None: case Opcode::DebugAnchor: case Opcode::DebugExit: return;
        case Opcode::Label: out_ << arg(0) << ":\n"; return;
        case Opcode::Constant: line("li " + dest() + "," + arg(0)); return;
        case Opcode::Address: address(dest(), arg(0)); return;
        case Opcode::Branch: {
            static constexpr const char* names[] = {"beq", "bne", "blt", "bge", "bltu", "bgeu"};
            line(std::string(names[immediate_at(i, 0)]) + " " + arg(1) + "," + arg(2) + "," + arg(3));
            return;
        }
        case Opcode::J:
            if (std::holds_alternative<machine::SymbolOperand>(i.operands.front())) text = "tail";
            line(text + " " + arg(0));
            return;
        case Opcode::Jr: case Opcode::Call: case Opcode::Jalr: line(text + " " + arg(0)); return;
        case Opcode::Ret: case Opcode::Trap: case Opcode::Nop: line(text); return;
        case Opcode::PatchLoad:
            line(std::string(mnemonic(access(true, i.patch->field_bits / 8))) + " " + dest() + ",0(" + arg(0) + ")");
            patch_cells_.try_emplace(i.patch->identity, &i);
            return;
        case Opcode::Builtin: {
            const auto& form = instruction_form(subtarget_.target(), {static_cast<unsigned>(immediate_at(i, 0))});
            text = form.assembly_mnemonic;
            for (unsigned n = 1; n < i.operands.size(); ++n) text += (n == 1 ? " " : ",") + arg(n);
            line(text, false);
            return;
        }
        default: break;
        }
        if (memory(op)) {
            const unsigned n = i.may_store ? 1 : 0;
            line(text + " " + (n ? arg(0) : dest()) + "," + arg(n + 1) + "(" + arg(n) + ")");
        } else {
            text += " " + dest();
            for (const auto& a : i.operands) text += "," + operand(a);
            line(text);
        }
    }
    void emit_frame_words(const Instruction& i) override {
        using F = machine::FrameOperation;
        const auto& e = *i.frame_effect;
        auto r = reg_name(e.base.id);
        if (e.operation == F::CopyBase) {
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
                line("li " + tmp + "," + std::to_string(offset));
                line("add " + tmp + "," + r + "," + tmp);
                r = tmp;
                offset = 0;
            }
            const auto op = access(e.operation == F::Restore, t.reg.mode.bits / 8);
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
        const bool wide = facts_.word_bits == 64;
        out_ << ".p2align " << (wide ? 3 : 2) << "\n" << table_label(hir_, f, index) << ":\n";
        for (auto id : f.jump_tables[index].entries) out_ << (wide ? "\t.quad " : "\t.long ") << block_label(id) << '\n';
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
