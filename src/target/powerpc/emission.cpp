// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/emission.hpp"

#include "backend/native/function_emitter.hpp"
#include "target/powerpc/frame.hpp"
#include "target/powerpc/machine.hpp"
#include "target/powerpc/passes.hpp"

namespace cross::powerpc {
namespace {

class Emitter final : public native::FunctionEmitter {
public:
    using FunctionEmitter::FunctionEmitter;

private:
    void begin_endings(const machine::Function& f, unsigned alignment) override {
        endings_.begin(f, hir_.function(f.source), options_, alignment,
                       1U << 25, 4, "\tb\t");
    }
    native::DenseSet reserved_units(const machine::Function& f) const override {
        const auto* abi = native::interfaces::abi_model(f.abi, subtarget_.target());
        return allocation_register_file(subtarget_, options_, *abi).reserved;
    }
    native::DenseSet written_units(std::string_view text) override {
        const auto sep = text.find(' ');
        const auto op = text.substr(0, sep);
        native::DenseSet writes(77);
        if (op == "bl" || op == "bcl" || op == "bctrl" || op == "mtlr") writes.insert(link_register);
        else if (op == "cror" || op == "stwcx.") writes.insert(flags);
        else if (op == "creqv" || op == "crxor") writes.insert(65);
        else if (op == "mtctr" || op == "bdnz" || op == "bdz") writes.insert(ctr);
        else if (op == "stwux") writes.insert(stack_pointer);
        else if (op != "dcbst" && !op.starts_with("st") && !op.starts_with("psq_st") && !op.starts_with('b') &&
                 !op.starts_with("tw") && sep != text.npos) {
            const auto name = text.substr(sep + 2, text.find(',') - sep - 2);
            if (const auto unit = physical_register(name)) {
                writes.insert(*unit);
                if (op == "lmw") for (unsigned r = *unit + 1; r < 32; ++r) writes.insert(r);
            }
        }
        if (op.ends_with('u') && (op.starts_with('l') || op.starts_with("st") || op.starts_with("psq_"))) {
            const auto start = text.find("(%") + 2;
            writes.insert(*physical_register(text.substr(start, text.find(')', start) - start)));
        }
        if (op.ends_with('.')) writes.insert(flags);
        if (op.starts_with("sraw") || op == "subfic" || op == "subfc" || op == "subfe" ||
            op == "subfze" || op == "addc" || op == "adde" || op == "addic" || op == "addze" || op == "addme")
            writes.insert(ca);
        return writes;
    }

    std::string operand(const machine::Operand& value, bool high = false, bool small = false) {
        if (const auto* reg = std::get_if<machine::RegisterOperand>(&value)) return register_name(reg->value.id);
        if (const auto* imm = std::get_if<machine::ImmediateOperand>(&value))
            return std::to_string(static_cast<std::int64_t>(imm->value));
        const auto* sym = std::get_if<machine::SymbolOperand>(&value);
        const auto name = std::holds_alternative<machine::LiteralPoolOperand>(value) ? literal(value)
                          : sym ? symbol(*sym) : branch_target(value);
        if (sym && sym->object && hir_.object(*sym->object).is_thread_local)
            return name + (high ? "@tprel@ha" : "@tprel@l");
        return name + (small ? "@sda21" : high ? "@ha" : "@l");
    }
    void builtin(const Instruction& i) {
        const auto& form = instruction_form(subtarget_.target(), {static_cast<unsigned>(immediate_at(i, 0))});
        std::string text(form.assembly_mnemonic);
        bool first = true;
        const auto append = [&](std::string_view arg) {
            text += first ? " " : ",";
            text += arg;
            first = false;
        };
        for (std::size_t n = 0; n <= form.operands.size(); ++n) {
            for (const auto& arg : form.assembly_literals) if (arg.position == n) append(arg.text);
            if (n == form.operands.size()) break;
            const auto& arg = i.operands[n + 1];
            if (const auto* label = std::get_if<machine::SymbolOperand>(&arg)) append(symbol(*label));
            else append(operand(arg));
        }
        // The model declares the register effects of the selected form.
        line(text, false);
    }
    void emit_target(const Instruction& i) override {
        const auto op = decode_opcode(i.opcode);
        auto text = std::string(opcode_name(i.opcode));
        switch (op) {
        case Opcode::Lmw: case Opcode::Stmw:
            line(text + " " + register_name((op == Opcode::Lmw ? i.defs : i.uses).front().id) +
                 "," + operand(i.operands[1]) + "(" + operand(i.operands[0]) + ")");
            return;
        case Opcode::Builtin: builtin(i); return;
        case Opcode::GetPc:
            line("bcl 20,31," + own_label("pc"));
            endings_.barrier();
            out_ << own_label("pc") << ":\n";
            return;
        case Opcode::GotHigh: case Opcode::GotLow:
            line(text + " " + register_name(i.defs[0].id) + "," + operand(i.operands[0]) +
                 ",(_GLOBAL_OFFSET_TABLE_-" + own_label("pc") + (op == Opcode::GotHigh ? ")@ha" : ")@l"));
            return;
        case Opcode::GotLoad: {
            const auto& value = i.operands.back();
            const auto* sym = std::get_if<machine::SymbolOperand>(&value);
            const auto name = std::holds_alternative<machine::LiteralPoolOperand>(value) ? literal(value)
                              : sym ? symbol(*sym) : branch_target(value);
            line("lwz " + register_name(i.defs[0].id) + "," + name + "@got(" + operand(i.operands[0]) + ")");
            return;
        }
        case Opcode::TlsLoad: case Opcode::TlsAdd: {
            const auto dst = register_name(i.defs.front().id);
            const auto base = operand(i.operands.front());
            const auto name = symbol(std::get<machine::SymbolOperand>(i.operands.back()));
            if (op == Opcode::TlsLoad) line("lwz " + dst + "," + name + "@got@tprel(" + base + ")");
            else line("add " + dst + "," + base + "," + name + "@tls");
            return;
        }
        case Opcode::PatchLoad: {
            const auto dst = i.defs.front();
            const auto load = access(true, floating(dst.id), i.patch->field_bits / 8);
            line(std::string(opcode_name(load)) + " " + register_name(dst.id) + ",0(" + operand(i.operands[0]) + ")");
            patch_cells_.try_emplace(i.patch->identity, &i);
            return;
        }
        case Opcode::None: case Opcode::DebugAnchor: case Opcode::DebugExit: return;
        case Opcode::LocalLabel: out_ << branch_target(i.operands[0]) << ":\n"; return;
        case Opcode::ExitLabel: endings_.barrier(); out_ << own_label("exit") << ":\n"; return;
        case Opcode::BExit: {
            const auto id = hir::FunctionId{static_cast<std::uint32_t>(immediate_at(i, 0))};
            line("b .Lcross.ppc." + hir::label_stem(hir_.function(id)) + ".exit");
            return;
        }
        case Opcode::B: case Opcode::Bl: {
            const auto* sym = std::get_if<machine::SymbolOperand>(&i.operands[0]);
            std::string suffix;
            if (sym && sym->relocation == plt_call) suffix = "@plt";
            else if (sym && sym->function && options_.position_independent && !options_.pie &&
                     hir_.function(*sym->function).linkage == Linkage::Global) suffix = "@local";
            line(text + " " + (sym ? symbol(*sym) : branch_target(i.operands[0])) + suffix);
            return;
        }
        case Opcode::Bc: {
            const auto test = immediate_at(i, 0);
            if (i.uses.front() == hard(ctr)) {
                line(std::string(test & 4 ? "bdnz " : "bdz ") + branch_target(i.operands[1]));
                return;
            }
            line(std::string(test & 4 ? "bc 4," : "bc 12,") + std::to_string(test & 3) + "," +
                 branch_target(i.operands[1]));
            return;
        }
        case Opcode::Sync: case Opcode::Trap: case Opcode::Nop: case Opcode::Blr: case Opcode::Bctr: case Opcode::Bctrl:
            line(text);
            return;
        case Opcode::Mtctr: line("mtctr " + operand(i.operands[0])); return;
        case Opcode::Mfcr: case Opcode::Mflr: line(text + " " + register_name(i.defs[0].id)); return;
        default: break;
        }
        if (memory(op)) {
            const auto index = i.may_store ? 1U : 0U;
            if (i.defs.size() + index == 2) text += 'u';
            const auto data = index ? operand(i.operands[0]) : register_name(i.defs[0].id);
            const auto base = operand(i.operands[index]);
            const auto offset = operand(i.operands[index + 1], false, data_register(i.uses[index]));
            const auto suffix = quantized(op)
                ? "," + operand(i.operands[index + 2]) + "," + operand(i.operands[index + 3]) : "";
            if (std::holds_alternative<machine::RegisterOperand>(i.operands[index + 1]))
                line(text + "x " + data + "," + base + "," + offset + suffix);
            else line(text + " " + data + "," + offset + "(" + base + ")" + suffix);
            return;
        }
        const bool explicit_output = op != Opcode::Cror && op != Opcode::Creqv && op != Opcode::Crxor &&
                                     op != Opcode::Stwcx && op != Opcode::Stwux && !i.defs.empty();
        if (explicit_output) text += " " + register_name(i.defs[0].id);
        bool first = !explicit_output;
        for (const auto& arg : i.operands) {
            text += first ? " " : ",";
            text += operand(arg, op == Opcode::Lis || op == Opcode::Addis,
                            op == Opcode::Addi && data_register(i.uses.front()));
            first = false;
        }
        line(text);
    }

    void emit_frame_words(const Instruction& i) override {
        const auto& e = *i.frame_effect;
        using F = machine::FrameOperation;
        if (e.operation == F::AdjustStack) {
            const bool borrow = i.opcode == Opcode::FrameChainBorrow;
            const bool chain = borrow || i.opcode == Opcode::FrameChain;
            const auto* abi = native::interfaces::abi_model(function_->abi, subtarget_.target());
            const auto offset = chain ? *abi->back_chain : 0U;
            const auto delta = e.stack_delta + static_cast<std::int64_t>(offset);
            if (fits(e.stack_delta)) {
                if (chain) line("stwu %r1," + std::to_string(delta) + "(%r1)");
                else line("addi %r1,%r1," + std::to_string(delta));
            } else if (i.clobbers.empty()) {
                line("addis %r1,%r1," + std::to_string(delta >> 16));
            } else {
                const auto tmp = register_name(i.clobbers.front().id);
                const auto slot = borrow ? std::to_string(*abi->link_word) : "";
                if (!slot.empty()) line("stw " + tmp + "," + slot + "(%r1)");
                if (delta < 0) {
                    line("lis " + tmp + "," + std::to_string(delta >> 16));
                    if (delta & 65535) line("ori " + tmp + "," + tmp + "," + std::to_string(delta & 65535));
                }
                line((chain ? "stwux %r1,%r1," : "add %r1,%r1,") + tmp);
                if (!slot.empty()) {
                    line("lwz " + tmp + ",0(%r1)");
                    line("lwz " + tmp + "," + slot + "(" + tmp + ")");
                }
            }
            // The update form writes the address of the chain word to r1.
            if (offset) line("addi %r1,%r1,-" + std::to_string(offset));
            return;
        }
        if (e.operation == F::CopyBase) {
            line("mr " + register_name(e.destination->id) + "," + register_name(e.base.id));
            return;
        }
        const auto& transfer = e.transfers.front();
        const bool load = e.operation == F::Restore;
        const bool lr = transfer.reg.id == link_register;
        if (lr && load) {
            line("mtlr " + register_name(i.clobbers.front().id));
            return;
        }
        const auto data = register_name(lr ? i.clobbers.front().id : transfer.reg.id);
        if (lr) line("mflr " + data);
        const auto base = fits(transfer.offset) ? "%r1" : register_name(i.clobbers.back().id);
        if (!load && !fits(transfer.offset)) {
            const auto high = (static_cast<std::int64_t>(transfer.offset) + 32768) >> 16;
            line("addis " + base + ",%r1," + std::to_string(static_cast<std::int16_t>(high)));
        }
        const auto offset = static_cast<std::int16_t>(transfer.offset);
        const auto op = e.transfers.size() > 1 ? (load ? "lmw" : "stmw")
            : opcode_name(access(load, floating(transfer.reg.id), transfer.reg.mode.bits / 8));
        line(std::string(op) + " " + data + "," + std::to_string(offset) + "(" + base + ")");
    }
    std::optional<Place> slot_place(const machine::Function& f, const machine::StackSlot& slot) const override {
        if (!slot.frame_offset) return {};
        if (f.frame.program->target_stack_effects && slot.kind != machine::StackSlotKind::IncomingArgument) return {};
        return Place{slot_base(f, slot), *slot.frame_offset};
    }
    Place frame_base(const machine::Function& f) const override {
        return {f.frame.has_frame_pointer ? powerpc::frame_base(f) : stack_pointer, f.frame.program->stack_size};
    }
    std::string local_label(std::uint64_t id) const override { return own_label("local." + std::to_string(id)); }
    void emit_jump_table(const machine::Function& function, std::size_t index) override {
        out_ << ".p2align 2\n" << table_label(hir_, function, index) << ":\n";
        const auto suffix = options_.position_independent ? "-" + table_label(hir_, function, index) : "";
        for (const auto entry : function.jump_tables[index].entries)
            out_ << "\t.long " << block_label(entry) << suffix << '\n';
    }
};

} // namespace

mir::ManagedAssembly emit_assembly(const machine::Module& module, const hir::Module& hir_module,
                                   const Subtarget& subtarget, const CompilerOptions& options,
                                   Diagnostics& diagnostics, native::DebugInfo* debug) {
    // Even single-precision values are doubles in the FPRs.
    if (debug) debug->widened_floats(dwarf_register(32), dwarf_register(63));
    return Emitter::run(module, subtarget, [&](const Subtarget& selected) {
        return Emitter(hir_module, selected, options, diagnostics, debug, target_facts());
    });
}

} // namespace cross::powerpc
