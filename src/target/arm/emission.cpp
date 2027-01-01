// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/interfaces.hpp"
#include "target/arm/machine.hpp"

#include "backend/native/function_emitter.hpp"
#include "backend/native/tls.hpp"
#include "middle/mir_share.hpp"

#include <bit>
#include <charconv>

namespace cross::arm {
namespace {

constexpr const char* conditions[] = {"eq","ne","cs","cc","mi","pl","vs","vc","hi","ls","ge","lt","gt","le",""};

class Emitter final : public native::FunctionEmitter {
public:
    using FunctionEmitter::FunctionEmitter;
private:
    const Encoding encoding{subtarget_};
    unsigned next_stub{};
    std::string descriptor_symbol(const machine::Operand& operand) const {
        auto reference = std::get<machine::SymbolOperand>(operand);
        const auto& object = hir_.object(*reference.object);
        if (native::needs_local_tls_alias(object, options_)) reference.name = native::local_tls_alias(object);
        return symbol(reference);
    }
    bool thumb_entry{};
    const AbiEntry* interrupt_{};
    bool save_fp_{};
    bool prefix_{};
    bool banked_ip_{};
    bool tagged_symbol() const override { return encoding.thumb || thumb_entry; }
    void emit_entry() override {
        if (interrupt_) {
            if (cfi_) out_ << ".cfi_signal_frame\n";
            if (!prefix_) return;
            // Save the original SP above the aligned frame. The return
            // address in LR is banked, IP only on some entries.
            if (!encoding.thumb && interrupt_->return_subtract)
                line("sub lr,lr,#" + std::to_string(interrupt_->return_subtract), false);
            line(banked_ip_ ? "push {lr}" : "push {r12,lr}", false);
            line("add r12,sp,#" + std::to_string(banked_ip_ ? 4 : 8), false);
            line("bic lr,r12,#7", false);
            line("sub lr,lr,#16", false);
            line("mov sp,lr", false);
            line("str r12,[sp]", false);
            if (cfi_) out_ << ".cfi_offset 13, 0\n";
            if (save_fp_) {
                line("vmrs r12,fpscr", false);
                line("str r12,[sp,#4]", false);
            }
            return;
        }
        if (!thumb_entry) return;
        // Present an ordinary Thumb symbol to callers, including tail
        // branches and ARMv4T callers without BLX. BX reads PC + 4.
        out_ << "\tbx pc\n\tnop\n.arm\n";
    }
    void begin_function(const machine::Function& f) override {
        const auto* abi = native::interfaces::abi_model(f.abi, subtarget_.target());
        interrupt_ = abi->interrupt_return == InterruptReturn::Ordinary ? nullptr : abi;
        if (interrupt_) {
            banked_ip_ = std::ranges::find(abi->call_clobbers, "r12") != abi->call_clobbers.end();
            save_fp_ = std::ranges::any_of(f.callee_saved_registers, [](auto reg) { return floating(reg.value); });
            prefix_ = f.frame.program->stack_size || f.frame.dynamic_stack;
            machine::for_each_instruction(f, [&](const auto& i) {
                prefix_ |= i.kind == machine::InstructionKind::Call;
                for (const auto* regs : {&i.defs, &i.clobbers}) for (auto r : *regs)
                    prefix_ |= r.id == lr || (!banked_ip_ && r.id == ip);
            });
        }
        const Encoding initial(subtarget_.translation());
        thumb_entry = !encoding.thumb && initial.t16 && mir::shared_operation(hir_.function(f.source));
        // Switching to A32 before a Thumb entry would align the preceding
        // section with zeroes instead of letting .p2align emit Thumb NOPs.
        if (!thumb_entry && encoding.thumb != initial.thumb)
            out_ << (encoding.thumb ? ".thumb\n" : ".arm\n");
        if (!encoding.thumb) return;
        // A debug build can share one emitter across the whole module.
        // Stub labels already have the function's prefix.
        next_stub = 0;
        // Static label tables use the source label, while the CFG and
        // debug records refer to a separate, even block address.
        for (const auto& binding : f.labels) {
            const auto& entity = hir_.labels.at(binding.label.value);
            out_ << ".type " << hir::local_label_symbol(hir_, entity) << ",%function\n";
        }
    }
    void begin_endings(const machine::Function& f, unsigned alignment) override {
        minimum_bytes_ = encoding.thumb ? 2 : 4;
        endings_.begin(f, hir_.function(f.source), options_, alignment,
                       encoding.t16 ? 2048U : encoding.thumb ? 1U << 24 : 1U << 25,
                       encoding.t16 ? 2 : 4, encoding.thumb && !encoding.t16 ? "\tb.w\t" : "\tb\t",
                       nullptr, minimum_bytes_);
    }
    native::DenseSet reserved_units(const machine::Function& f) const override {
        return register_file(subtarget_, options_, *native::interfaces::abi_model(f.abi, subtarget_.target())).reserved;
    }
    native::DenseSet written_units(std::string_view text) override {
        native::DenseSet writes(fpscr + 1);
        const auto space = text.find(' ');
        auto op = text.substr(0, space);
        if (const auto dot = op.find('.'); dot != op.npos && dot) op = op.substr(0, dot);
        if (predicate_condition(*emitted_)) op.remove_suffix(2);
        auto args = text.substr(space + 1);
        const auto take = [&] {
            const auto end = args.find_first_of(",}");
            const auto reg = args.substr(0, end);
            const auto lane = reg.find('[');
            if (auto id = unit(reg.substr(0, lane))) {
                // A lane in the upper D of a Q updates that Q.
                if (lane != reg.npos && !emitted_->defs.empty() && emitted_->defs[0].mode.bits == 128)
                    *id &= ~3U;
                if (lane != reg.npos && reg.substr(lane) == "[1]" && *id >= 48 &&
                    !emitted_->defs.empty() && high_lane(emitted_->defs[0])) ++*id;
                writes.insert(*id);
            }
            args = end == args.npos ? std::string_view{} : args.substr(end + 1);
        };
        const bool structure = op.size() == 4 && (op.starts_with("vld") || op.starts_with("vst")) &&
                               op.back() >= '1' && op.back() <= '4';
        if ((op.starts_with("ldr") || op.starts_with("str") || structure) &&
            (args.ends_with("]!") || args.find("],") != args.npos)) {
            const auto start = args.rfind('[') + 1;
            if (auto id = unit(args.substr(start, args.find_first_of(",]", start) - start))) writes.insert(*id);
        }
        if (op == "vzip" || op == "vuzp" || op == "vtrn") {
            take();
            take();
        } else if (structure && op.starts_with("vld")) {
            args = args.substr(1, args.find('}') - 1);
            while (!args.empty()) take();
        } else if (op == "mrc") {
            args.remove_prefix(args.find(',', args.find(',') + 1) + 1);
            take();
        } else if (op == "bl" || op == "blx") writes.insert(lr);
        else if (op == "vmrs") writes.insert(apsr);
        else if (op.starts_with("vcmp")) writes.insert(fpscr);
        else if (op.starts_with("stm") || op.starts_with("ldm") || op == "vstmdb" || op == "vldmia" ||
                 op == "push" || op == "pop") {
            if (op == "push" || op == "pop") writes.insert(sp);
            else if (const auto mark = args.find('!'); mark != args.npos) {
                if (auto base = unit(args.substr(0, mark))) writes.insert(*base);
            }
            args.remove_prefix(args.find('{') + 1);
            if (op.starts_with("ldm") || op == "vldmia" || op == "pop") while (!args.empty()) take();
        } else if (op.starts_with("cmp") || op == "tst" || op == "cmn" || op == "teq") writes.insert(apsr);
        else if (op != "b" && op != "bx" && !(op.size() == 3 && op[0] == 'b' && op != "bic" && op != "bfi") &&
                 (!op.starts_with("str") || op.starts_with("strex")) && !op.starts_with("vst") && op != ".inst") {
            if (op == "ldrd" && !encoding.thumb) {
                if (auto id = unit(args.substr(0, args.find(',')))) writes.insert(*id + 1);
            } else if (op == "ldrd") take();
            take();
            if (op == "umull" || op == "smull" || op == "umlal" || op == "smlal" ||
                op == "umaal" || op == "ldrexd" || (op == "vmov" && args.starts_with("r") && args.find(",d") != args.npos)) take();
            if (op == "adds" || op == "subs" || op == "rsbs" || op == "ands" || op == "orrs" || op == "eors" ||
                op == "movs" || op == "mvns" || op == "adcs" || op == "sbcs" || op == "bics" || op == "lsls" ||
                op == "lsrs" || op == "asrs" || op == "rors" || op == "muls")
                writes.insert(apsr);
        }
        return writes;
    }
    std::string operand(const machine::Operand& arg) const {
        if (auto* r = std::get_if<machine::RegisterOperand>(&arg)) return name(r->value);
        if (auto* n = std::get_if<machine::ImmediateOperand>(&arg))
            return "#" + std::to_string(static_cast<std::int64_t>(n->value));
        return branch_target(arg);
    }
    void builtin(const Instruction& i) {
        const auto& form = instruction_form(subtarget_.target(), {static_cast<unsigned>(immediate_at(i, 0))});
        if (form.control == InstructionControlEffect::RawReturn) return line("bx r14");
        std::string text(form.assembly_mnemonic);
        for (std::size_t n = 1; n < i.operands.size(); ++n)
            text += (n == 1 ? " " : ",") + operand(i.operands[n]);
        line(text);
    }
    void emit_target(const Instruction& i) override {
        print_target(i);
        // Explicit condition operands (MovCc, Vselect, ...) are IT
        // slots too. Never enter or replace a suffix inside the bundle.
        if (encoding.thumb && endings_.active() && predicate_condition(i)) endings_.barrier();
    }
    void print_target(const Instruction& i) {
        const auto op = opcode(i.opcode);
        std::string text(mnemonic(i.opcode));
        const std::string suffix(mnemonic(i.condition_predicate));
        text += suffix;
        const auto arg = [&](unsigned n) { return operand(i.operands[n]); };
        const auto lane_name = [](machine::Register r) {
            return name(hard(r.id, 64)) + (r.id % 2 ? "[1]" : "[0]");
        };
        switch (op) {
        case Op::None: case Op::DebugAnchor: case Op::DebugExit: return;
        case Op::ArmBegin:
            out_ << ".p2align 2\n";
            line("bx pc");
            line("nop");
            out_ << ".arm\n";
            return;
        case Op::ArmEnd:
            line("add r12,pc,#1");
            line("bx r12");
            out_ << ".thumb\n";
            endings_.barrier();
            return;
        case Op::LongProduct: {
            // Read the cross terms before either destination is written.
            const auto hi = name(i.defs[1]);
            line("mul r12," + arg(2) + "," + arg(3));
            if (i.uses.size() == 6) line("mla r12," + arg(4) + "," + arg(5) + ",r12");
            line("umull " + name(i.defs[0]) + "," + hi + "," + arg(0) + "," + arg(1));
            line("add " + hi + "," + hi + ",r12");
            return;
        }
        case Op::It: {
            const auto cc = immediate_at(i, 0);
            for (unsigned n = 1; n < i.operands.size(); ++n)
                text += immediate_at(i, n) == cc ? 't' : 'e';
            line(text + " " + conditions[cc], false);
            return;
        }
        case Op::Cbz: case Op::Cbnz:
            line(text + " " + arg(0) + "," + branch_target(i.operands[1]), false);
            return;
        case Op::PcTable: pc_table(i); return;
        case Op::Tbb: case Op::Tbh: inline_table(i, op == Op::Tbb); return;
        case Op::Label: out_ << branch_target(i.operands[0]) << ":\n"; return;
        case Op::ThreadPointer:
            if (encoding.t16) {
                out_ << ".p2align 2\n";
                line("bx pc");
                line("nop");
                out_ << ".arm\n";
            }
            line("mrc p15,0," + name(i.defs.front()) + ",c13,c0,3");
            if (encoding.t16) {
                line("add r12,pc,#1");
                line("bx r12");
                out_ << ".thumb\n";
                endings_.barrier();
            }
            return;
        case Op::Relative: case Op::GotAddress: case Op::TlsGot: case Op::TlsOffset: case Op::TlsDescriptor: {
            const auto reg = name(i.defs.front());
            const auto pool = branch_target(i.operands.front());
            line("ldr " + reg + "," + pool);
            if (op == Op::TlsOffset) return;
            out_ << pool << ".pc:\n";
            if (op == Op::TlsDescriptor) {
                // The loader supplies the resolver. The TLS_CALL relocation
                // permits the linker to replace the call with a no-op.
                out_ << "\t.reloc ., " << (encoding.thumb ? "R_ARM_THM_TLS_CALL" : "R_ARM_TLS_CALL")
                     << ", " << descriptor_symbol(i.operands[1]) << '\n';
                line(encoding.thumb ? ".inst.w 0xf000f800" : ".inst 0xeb000000");
                endings_.barrier();
                return;
            }
            line(encoding.thumb ? "add " + reg + ",pc" : "add " + reg + ",pc," + reg);
            endings_.barrier();
            if (op != Op::Relative) line("ldr " + reg + ",[" + reg + "]");
            return;
        }
        case Op::PoolWord: {
            endings_.barrier();
            if (i.operands.size() == 3) {
                const auto form = static_cast<Op>(immediate_at(i, 2));
                const auto pool = branch_target(i.operands.front());
                if (encoding.thumb) out_ << ".p2align 2\n";
                out_ << pool << ":\n";
                if (form == Op::Relative) {
                    out_ << "\t.long " << arg(1);
                    if (encoding.thumb && std::holds_alternative<machine::BlockOperand>(i.operands[1])) out_ << "+1";
                } else {
                    const auto reloc = form == Op::GotAddress ? "GOT_PREL" : form == Op::TlsOffset ? "TLS_LE32" :
                        form == Op::TlsGot ? "TLS_IE32" : "TLS_GOTDESC";
                    out_ << "\t.reloc ., R_ARM_" << reloc << ", "
                         << (form == Op::TlsDescriptor ? descriptor_symbol(i.operands[1]) : arg(1)) << "\n\t.long ";
                    if (form == Op::TlsOffset) {
                        out_ << "0\n";
                        return;
                    }
                    out_ << '.';
                }
                const auto bias = form == Op::TlsDescriptor ? (encoding.thumb ? -1 : 0) : (encoding.thumb ? 4 : 8);
                out_ << "-" << pool << ".pc" << (bias < 0 ? "+" : "-") << (bias < 0 ? -bias : bias) << '\n';
                return;
            }
            if (encoding.thumb) out_ << ".p2align 2\n";
            out_ << branch_target(i.operands[0]) << ":\n\t.long ";
            if (auto* n = std::get_if<machine::ImmediateOperand>(&i.operands[1])) out_ << n->value;
            else {
                out_ << branch_target(i.operands[1]);
                if (encoding.thumb && std::holds_alternative<machine::BlockOperand>(i.operands[1])) out_ << "+1";
            }
            out_ << '\n';
            return;
        }
        case Op::Literal: case Op::Vliteral:
            line(std::string(op == Op::Literal ? "ldr" : "vldr") + suffix + " " +
                 name(i.defs[0]) + "," + branch_target(i.operands[0]));
            return;
        case Op::LinkCc: case Op::LongCc: case Op::FarCc: case Op::Far: {
            const auto base = own_label("branch." + std::to_string(next_stub++));
            const bool cc = op != Op::Far;
            if (cc) line(std::string("b") + conditions[immediate_at(i, 0) ^ 1] + " " + base + ".end");
            const auto dest = branch_target(i.operands[cc]);
            if (op == Op::LongCc) line("b " + dest);
            else if (op == Op::LinkCc) line("bl " + dest);
            else {
                const auto reg = name(hard(thumb_scratch(subtarget_, options_)));
                line("ldr " + reg + "," + base);
                if (options_.position_independent) {
                    out_ << base << ".pc:\n";
                    line("add " + reg + ",pc");
                }
                line("bx " + reg);
                out_ << ".p2align 2\n" << base << ":\n\t.long " << dest << "+1";
                if (options_.position_independent) out_ << "-" << base << ".pc-4";
                out_ << '\n';
            }
            if (cc) out_ << base << ".end:\n";
            return;
        }
        case Op::B: case Op::Bl: line(text + " " + branch_target(i.operands[0])); return;
        case Op::Bx: case Op::Blx:
            if (encoding.t16 && op == Op::Blx && !encoding.blx) {
                // ARMv4T has no register BLX. BL supplies the Thumb
                // return bit and the near stub exchanges states.
                const auto base = own_label("call." + std::to_string(next_stub++));
                line("bl " + base);
                if (debug_) debug_->mark_call_return(out_);
                line("b " + base + ".end");
                out_ << base << ":\n";
                line("bx " + arg(0));
                out_ << base << ".end:\n";
                return;
            }
            if (encoding.t16 && std::holds_alternative<machine::SymbolOperand>(i.operands[0]))
                return line("bx " + name(i.uses.back()));
            line(std::string(op == Op::Bx || (!encoding.t16 && !subtarget_.has_feature("v5te")) ? "bx " : "blx ") + arg(0));
            return;
        case Op::Bcc: line(std::string("b") + conditions[immediate_at(i, 0)] + " " + branch_target(i.operands[1])); return;
        case Op::ReturnCc: line(text + conditions[immediate_at(i, 0)] + " r14"); return;
        case Op::Return:
            if (!interrupt_) return line("bx " + (i.operands.empty() ? "r14" : operand(i.operands[0])));
            if (prefix_) {
                if (save_fp_) {
                    line("ldr r12,[sp,#4]", false);
                    line("vmsr fpscr,r12", false);
                }
                line("ldr r12,[sp]", false);
                line("mov sp,r12", false);
                if (cfi_) out_ << ".cfi_restore 13\n";
                if (!encoding.thumb)
                    return line(banked_ip_ ? "ldmdb sp,{pc}^" : "ldmdb sp,{r12,pc}^", false);
                line(banked_ip_ ? "ldr lr,[sp,#-4]" : "ldmdb sp,{r12,lr}", false);
            }
            if (!encoding.thumb && !interrupt_->return_subtract) return line("movs pc,lr", false);
            return line("subs pc,lr,#" + std::to_string(interrupt_->return_subtract), false);
        case Op::Vmov:
            if (high_lane(i.defs[0])) return line("vmov.32 " + lane_name(i.defs[0]) + "," + arg(0));
            if (high_lane(i.uses[0])) return line("vmov.32 " + name(i.defs[0]) + "," + lane_name(i.uses[0]));
            break;
        case Op::NldFields: case Op::NstFields: {
            const bool store = op == Op::NstFields;
            const auto n = immediate_at(i, 2);
            auto list = text + std::to_string(n) + "." + std::to_string(immediate_at(i, 1)) + " {";
            for (unsigned k = 0; k < n; ++k) {
                if (k) list += ",";
                list += name(store ? i.uses[k + 1] : i.defs[k]);
            }
            line(list + "},[" + arg(0) + (i.operands.size() == 4 ? "]!" : "]"));
            return;
        }
        case Op::Nld2: case Op::Nst2: {
            const auto& pair = op == Op::Nld2 ? i.defs : i.uses;
            line(text + std::to_string(immediate_at(i, 1)) + " {" + name(pair[0]) + "," +
                 name(pair[1]) + "},[" + arg(0) + "]!");
            return;
        }
        case Op::Nload: case Op::Nstore: {
            const auto& regs = op == Op::Nload ? i.defs : i.uses;
            const auto data = regs[0];
            if (high_lane(data)) text.replace(text.find('.'), 2, ".32");
            auto list = high_lane(data) ? lane_name(data) : name(data);
            if (regs.size() == 3) list += "," + name(regs[1]);
            line(text + " {" + list + "},[" + arg(0) +
                 (i.operands.size() == 2 ? "]!" : "]"));
            return;
        }
        case Op::Nzip: case Op::Nuzp: case Op::Ntrn:
            line(text + std::to_string(immediate_at(i, 2)) + " " + name(i.defs[0]) + "," + name(i.defs[1]));
            return;
        case Op::Ndup:
            line(text + "." + std::to_string(immediate_at(i, 1)) + " " + name(i.defs[0]) + "," + arg(0));
            return;
        case Op::Nextract: case Op::Ninsert: case Op::Nlane: {
            const unsigned n = op == Op::Ninsert ? 2 : 1;
            const auto bits = immediate_at(i, n), index = immediate_at(i, n + 1);
            auto data = op == Op::Ninsert ? i.defs.front() : i.uses.front();
            const auto offset = index * bits;
            data.mode.bits = 64;
            if (offset >= 64) data.id += 2;
            const auto lane = name(data) + "[" + std::to_string(offset % 64 / bits) + "]";
            text += ".";
            if (op == Op::Nextract && bits != 32) text += immediate_at(i, 3) ? "s" : "u";
            text += std::to_string(bits) + " ";
            line(text + (op == Op::Ninsert ? lane + "," + arg(1) : name(i.defs[0]) + "," + lane));
            return;
        }
        case Op::Npadal: case Op::Nspadal:
            line(text + std::to_string(immediate_at(i, 2)) + " " + name(i.defs[0]) + "," + arg(1));
            return;
        case Op::Vmla: case Op::Vmls: case Op::Vnmls:
            text += ".f" + std::to_string(i.defs[0].mode.bits);
            [[fallthrough]];
        case Op::Nsmlal: case Op::Numlal:
        case Op::Nselect: case Op::Nmla: case Op::Nmls: case Op::Nfma: case Op::Nfmla:
            if (op == Op::Nmla || op == Op::Nmls || op == Op::Nsmlal || op == Op::Numlal) text += std::to_string(immediate_at(i, 3));
            line(text + " " + name(i.defs[0]) + "," + arg(1) + "," + arg(2));
            return;
        case Op::Vmrs: line("vmrs apsr_nzcv,fpscr"); return;
        case Op::Vcmp: line(text + ".f" + std::to_string(i.uses[0].mode.bits) + " " + arg(0) + "," + arg(1)); return;
        case Op::Vselect:
            line(text + conditions[immediate_at(i, 1)] + ".f" + std::to_string(i.defs[0].mode.bits) +
                 " " + name(i.defs[0]) + "," + arg(0));
            return;
        case Op::Vcopy:
            if (std::holds_alternative<machine::ImmediateOperand>(i.operands[0])) {
                const auto bits = std::get<machine::ImmediateOperand>(i.operands[0]).value;
                const auto width = i.defs[0].mode.bits;
                const double n = width == 32 ? std::bit_cast<float>(static_cast<unsigned>(bits)) :
                                               std::bit_cast<double>(bits);
                char buf[32];
                const auto end = std::to_chars(std::begin(buf), std::end(buf), n, std::chars_format::fixed).ptr;
                std::string value(buf, end);
                if (value.find('.') == value.npos) value += ".0";
                line(text + ".f" + std::to_string(width) + " " + name(i.defs[0]) + ",#" + value);
                return;
            }
            [[fallthrough]];
        case Op::Vadd: case Op::Vsub: case Op::Vmul: case Op::Vdiv:
        case Op::Vabs: case Op::Vneg: case Op::Vsqrt:
            if (i.defs[0].mode.bits != 128) text += ".f" + std::to_string(i.defs[0].mode.bits);
            break;
        case Op::Vcvt: case Op::Vsigned: case Op::Vunsigned: case Op::VtoSigned: case Op::VtoUnsigned:
            text += op == Op::VtoSigned ? ".s32" : op == Op::VtoUnsigned ? ".u32" : ".f" + std::to_string(i.defs[0].mode.bits);
            text += op == Op::Vsigned ? ".s32" : op == Op::Vunsigned ? ".u32" : ".f" + std::to_string(i.uses[0].mode.bits);
            break;
        case Op::MovCc: line(text + conditions[immediate_at(i, 1)] + " " + name(i.defs[0]) + "," + arg(0)); return;
        case Op::Usat:
            line(text + " " + name(i.defs[0]) + "," + arg(0) + "," + arg(1) +
                 (i.operands.size() == 3 ? ",asr " + arg(2) : ""));
            return;
        case Op::AddLsl: line(text + " " + name(i.defs[0]) + "," + arg(0) + "," + arg(1) + ",lsl " + arg(2)); return;
        case Op::Ldm: case Op::Stm: {
            const auto& data = op == Op::Ldm ? i.defs : i.uses;
            const auto count = immediate_at(i, 2);
            const auto offset = static_cast<std::int64_t>(immediate_at(i, 1));
            if (offset > 0) text.replace(3, 2, "ib");
            if (offset < 0) text.replace(3, 2, offset == -4 * static_cast<int>(count) ? "db" : "da");
            const bool advance = i.defs.size() > (op == Op::Ldm ? count : 0U);
            text += " " + arg(0) + (advance ? "!,{" : ",{") + name(data[0]);
            for (unsigned n = 1; n < count; ++n) text += "," + name(data[n]);
            line(text + "}");
            return;
        }
        case Op::Ldrd: case Op::Strd: {
            const auto& data = op == Op::Ldrd ? i.defs : i.uses;
            text += " " + name(data[0]);
            if (encoding.thumb) text += "," + name(data[1]);
            line(text + ",[" + arg(0) + "," + arg(1) + "]");
            return;
        }
        case Op::Barrier:
            line(subtarget_.has_feature("v7-m") ? "dmb sy" : subtarget_.has_feature("v7-a") ? "dmb ish" : "mcr p15,0,r12,c7,c10,5", false);
            return;
        case Op::Clrex: line(text, false); return;
        case Op::Ldrexd:
            line(text + " " + name(i.defs[0]) + "," + name(i.defs[1]) + ",[" + arg(0) + "]");
            return;
        case Op::Strexd:
            line(text + " " + name(i.defs[0]) + "," + arg(0) + "," + arg(1) + ",[" + arg(2) + "]");
            return;
        case Op::Ldrex: case Op::Ldrexb: case Op::Ldrexh:
            line(text + " " + name(i.defs[0]) + ",[" + arg(0) + "]");
            return;
        case Op::Strex: case Op::Strexb: case Op::Strexh:
            line(text + " " + name(i.defs[0]) + "," + arg(0) + ",[" + arg(1) + "]");
            return;
        case Op::Trap: line(encoding.thumb ? "udf #0" : ".inst 0xe7f000f0"); return;
        case Op::Nop: line(encoding.t16 ? "mov r8,r8" : "mov r0,r0", false); return;
        case Op::Builtin: builtin(i); return;
        case Op::PatchLoad:
            line("ldr " + name(i.defs[0]) + ",[" + arg(0) + "]");
            patch_cells_.try_emplace(i.patch->identity, &i);
            return;
        default: break;
        }
        if ((op >= Op::Nround && op <= Op::Nrev64) || (op >= Op::Nfmin && op <= Op::Nclz)) {
            const auto n = unsigned(i.uses.size());
            text += std::to_string(immediate_at(i, n)) + " " + name(i.defs[0]);
            for (unsigned k = 0; k < i.operands.size(); ++k)
                if (k != n) text += "," + arg(k);
            line(text);
            return;
        }
        if (memory(op)) {
            const auto n = i.may_store ? 1U : 0U;
            const auto data = n ? arg(0) : name(i.defs[0]);
            if (i.operands.size() == n + 3 && std::holds_alternative<machine::ImmediateOperand>(i.operands[n + 1])) {
                const auto mode = immediate_at(i, n + 1) ? "," + arg(n + 2) + "]!" : "]," + arg(n + 2);
                line(text + " " + data + ",[" + arg(n) + mode);
                return;
            }
            text += " " + data + ",[" + arg(n) + "," + arg(n + 1);
            if (i.operands.size() > n + 2) text += ",lsl " + arg(n + 2);
            line(text + "]");
            return;
        }
        bool first = true;
        for (const auto r : i.defs) {
            if (r.id == apsr) continue;
            text += (first ? " " : ",") + name(r);
            first = false;
        }
        const bool rotate = (op >= Op::Uxtb && op <= Op::Sxth && i.operands.size() == 2) ||
                            ((op == Op::Uxtab || op == Op::Uxtah) && i.operands.size() == 3);
        const bool unary = op == Op::Mov || op == Op::Mvn || op == Op::Movs || op == Op::Mvns;
        const bool data = (op >= Op::Add && op <= Op::Bic) || (op >= Op::Cmn && op <= Op::CmpEq) ||
                          op == Op::Adcs || op == Op::Sbcs || op == Op::Bics;
        const bool shift = unary ? i.operands.size() == 3 : data && i.operands.size() == 4;
        const auto count = i.operands.size() - (rotate ? 1 : shift ? 2 : 0);
        for (std::size_t n = 0; n < count; ++n) {
            text += (first ? " " : ",") + operand(i.operands[n]);
            first = false;
        }
        if (rotate) text += ",ror " + operand(i.operands.back());
        if (shift) {
            text += ',';
            text += mnemonic(machine::TargetOpcodeId{static_cast<unsigned>(immediate_at(i, count))});
            text += " " + operand(i.operands.back());
        }
        line(text);
    }
    // EHABI compact model, personality routines 0 (inline) and 1
    // (additional words in .ARM.extab). Run the inverse frame program.
    void target_unwind(const machine::Function& f, std::string_view start) override {
        using F = machine::FrameOperation;
        std::vector<unsigned> bytes;
        unsigned skip = 0;
        const auto advance = [&] {
            if (skip >= 516) {
                bytes.push_back(0xb2);
                auto n = (skip - 516) / 4;
                do {
                    bytes.push_back((n & 127) | (n >= 128 ? 128 : 0));
                    n >>= 7;
                } while (n);
                skip = 0;
            }
            while (skip) {
                auto n = std::min(skip, 256U);
                bytes.push_back(n / 4 - 1);
                skip -= n;
            }
        };
        for (const auto& i : f.frame.program->epilogue) {
            if (!i.frame_effect) continue;
            const auto& e = *i.frame_effect;
            if (e.operation == F::AdjustStack) {
                skip += static_cast<unsigned>(e.stack_delta);
                continue;
            }
            if (e.operation == F::Restore)
                skip += static_cast<unsigned>(e.transfers.front().offset);
            advance();
            if (e.operation == F::CopyBase) {
                bytes.push_back(0x90 | e.base.id);
                continue;
            }
            const auto first = e.transfers.front().reg.id;
            if (floating(first)) {
                bytes.push_back(0xc9);
                bytes.push_back(((first - 16) / 2 << 4) | (static_cast<unsigned>(e.transfers.size()) / 2 - 1));
                continue;
            }
            unsigned mask = 0;
            for (const auto& t : e.transfers) mask |= 1U << t.reg.id;
            if (mask & 15) {
                bytes.push_back(0xb1);
                bytes.push_back(mask & 15);
            }
            if (mask >> 4) {
                bytes.push_back(0x80 | (mask >> 12));
                bytes.push_back((mask >> 4) & 255);
            }
        }
        advance();
        const bool more = bytes.size() > 3;
        const auto word = [&](unsigned prefix, unsigned n) {
            for (unsigned i = 0; i < n; ++i) {
                prefix = (prefix << 8) | (bytes.empty() ? 0xb0 : bytes.front());
                if (!bytes.empty()) bytes.erase(bytes.begin());
            }
            out_ << "\t.long " << prefix << '\n';
        };
        out_ << ".pushsection .ARM.exidx,\"ao\",%0x70000001," << start << "\n.p2align 2\n"
             << "\t.reloc ., R_ARM_NONE, __aeabi_unwind_cpp_pr" << more << '\n'
             << "\t.reloc ., R_ARM_PREL31, " << start << "\n\t.long 0\n";
        if (!more) word(0x80, 3);
        else {
            out_ << "\t.reloc ., R_ARM_PREL31, " << start << ".extab\n\t.long 0\n.popsection\n"
                 << ".pushsection .ARM.extab,\"a\",%progbits\n.p2align 2\n" << start << ".extab:\n";
            word(0x8100 | ((static_cast<unsigned>(bytes.size()) + 1) / 4), 2);
            while (!bytes.empty()) word(0, 4);
            // Personality 1 scans descriptors after the unwind opcodes.
            // Without a terminator it can read the next function's table.
            out_ << "\t.long 0\n";
        }
        out_ << ".popsection\n";
    }
    void emit_frame_words(const Instruction& i) override {
        const auto& e = *i.frame_effect;
        using F = machine::FrameOperation;
        if (e.operation == F::AdjustStack) {
            if (encoding.t16 && std::abs(e.stack_delta) > 508) {
                const auto temp = name(i.clobbers.front());
                const auto n = static_cast<unsigned>(std::abs(e.stack_delta));
                unsigned shift = 24;
                while (!(n >> shift)) shift -= 8;
                line("movs " + temp + ",#" + std::to_string(n >> shift));
                while (shift) {
                    shift -= 8;
                    line("lsls " + temp + "," + temp + ",#8");
                    if (const auto byte = (n >> shift) & 255)
                        line("adds " + temp + ",#" + std::to_string(byte));
                }
                if (e.stack_delta < 0) line("rsbs " + temp + "," + temp + ",#0");
                return line("add r13," + temp);
            }
            line(std::string(e.stack_delta < 0 ? "sub" : "add") + " r13,r13,#" + std::to_string(std::abs(e.stack_delta)));
        } else if (e.operation == F::CopyBase) {
            line("mov " + name(*e.destination) + "," + name(e.base));
        } else {
            if (encoding.t16 && e.transfers.front().reg.id >= 8) {
                // High registers pass through low ones, in the same order.
                std::vector<std::string> low;
                for (const auto r : i.clobbers) low.push_back(name(r));
                if (low.empty()) low.push_back(name(hard(thumb_scratch(subtarget_, options_))));
                std::string list;
                for (const auto& r : low) list += (list.empty() ? "{" : ",") + r;
                list += '}';
                const auto count = e.transfers.size();
                if (e.operation == F::Save) {
                    for (std::size_t n = 0; n < count; ++n) line("mov " + low[n] + "," + name(e.transfers[n].reg));
                    line("push " + list);
                } else {
                    line("pop " + list);
                    if (cfi_) {
                        // Between POP and MOV, SP has changed but the
                        // high register still has its saved location.
                        auto popped = e;
                        popped.transfers.clear();
                        cfi_frame_.transition(out_, cfi_state_, cfi_frame_.after(cfi_state_, popped));
                    }
                    // A return branches to what the link passes through.
                    if (i.opcode == Op::Return) return;
                    for (std::size_t n = 0; n < count; ++n) line("mov " + name(e.transfers[n].reg) + "," + low[n]);
                }
                return;
            }
            std::string text = e.operation == F::Save ? "stmdb r13!,{" : "ldmia r13!,{";
            if (floating(e.transfers.front().reg.id)) text.insert(0, "v");
            else if (encoding.thumb) text = e.operation == F::Save ? "push {" : "pop {";
            if (encoding.t16) {
                const auto extra = static_cast<unsigned>(e.transfers.front().offset) / 4;
                for (unsigned r = 4 - extra; r < 4; ++r) {
                    if (text.back() != '{') text += ',';
                    text += name(hard(r));
                }
            }
            // A list of D registers moves two words at a time.
            const auto first = e.transfers.front().reg.id;
            const bool doubles = floating(first) && first % 2 == 0 && e.transfers.size() % 2 == 0;
            for (std::size_t n = 0; n < e.transfers.size(); n += doubles ? 2 : 1) {
                const auto reg = e.transfers[n].reg;
                if (text.back() != '{') text += ',';
                text += name(doubles ? hard(reg.id, 64) : i.opcode == Op::Return && reg.id == lr ? hard(pc) : reg);
            }
            line(text + "}");
        }
    }
    void adjust_frame_state(const Instruction& i, native::CfiState& after) const override {
        const auto& e = *i.frame_effect;
        if (!encoding.t16 || e.operation != machine::FrameOperation::Restore ||
            e.transfers.front().reg.id < 8) return;
        auto moved = e;
        moved.stack_delta = 0; // POP already advanced the CFA.
        // At a branch through the popped register, the link is still the
        // one that the last call left.
        if (i.opcode == Op::Return) moved.transfers.clear();
        after = cfi_frame_.after(cfi_state_, moved);
    }
    std::optional<Place> slot_place(const machine::Function& f, const machine::StackSlot& s) const override {
        if (!s.frame_offset || (f.frame.program->target_stack_effects && s.kind != machine::StackSlotKind::IncomingArgument))
            return {};
        return Place{f.frame.has_frame_pointer ? fp : sp, *s.frame_offset};
    }
    Place frame_base(const machine::Function& f) const override {
        return {f.frame.has_frame_pointer ? fp : sp, f.frame.program->stack_size};
    }
    std::string local_label(std::uint64_t id) const override { return own_label("local." + std::to_string(id)); }
    void inline_table(const Instruction& i, bool bytes) {
        const auto index = immediate_at(i, 1);
        const auto base = table_name(hir_, *function_, index);
        std::map<unsigned, std::string> stubs;
        for (std::size_t n = 2; n < i.operands.size(); ++n) {
            if (const auto* id = std::get_if<machine::ImmediateOperand>(&i.operands[n]))
                stubs.emplace(static_cast<unsigned>(id->value), base + ".to." + std::to_string(id->value));
        }
        line(std::string(bytes ? "tbb [r15," : "tbh [r15,") + name(i.uses[0]) + (bytes ? "]" : ",lsl #1]"), false);
        out_ << base << ":\n";
        for (auto id : function_->jump_tables[index].entries) {
            const auto it = stubs.find(id.value);
            out_ << (bytes ? "\t.byte (" : "\t.short (") << (it == stubs.end() ? block_label(id) : it->second)
                 << "-" << base << ")/2\n";
        }
        if (bytes) out_ << ".p2align 1\n";
        for (const auto& [id, label] : stubs) {
            out_ << label << ":\n";
            line("b " + block_label({id}));
        }
    }
    void pc_table(const Instruction& i) {
        const auto index = immediate_at(i, 1);
        const auto& table = function_->jump_tables[index];
        const auto key = name(i.uses.front());
        // In A32 the load reads its own address plus eight as PC.
        if (table.bounded) line("cmp " + key + ",#" + std::to_string(table.entries.size()));
        if (options_.position_independent)
            line(std::string(table.bounded ? "addcc" : "add") + " r15,r15," + key + ",lsl #2", false);
        else line(std::string(table.bounded ? "ldrcc" : "ldr") + " r15,[r15," + key + ",lsl #2]", false);
        if (table.bounded) line("b " + block_label(table.fallback));
        else out_ << "\t.long 0\n";
        if (options_.position_independent) {
            for (auto id : table.entries) line("b " + block_label(id), false);
        } else table_words(*function_, index);
    }
    void emit_jump_table(const machine::Function& f, std::size_t index) override {
        if (encoding.table_branch(f.jump_tables[index].entries.size()) ||
            (!encoding.thumb && options_.optimize_for == OptimizationGoal::Speed)) return;
        table_words(f, index);
    }
    void table_words(const machine::Function& f, std::size_t index) {
        out_ << ".p2align 2\n" << table_name(hir_, f, index) << ":\n";
        for (const auto entry : f.jump_tables[index].entries) {
            out_ << "\t.long " << block_label(entry) << (encoding.thumb ? "+1" : "");
            if (options_.position_independent) out_ << "-" << table_name(hir_, f, index);
            out_ << '\n';
        }
    }
};

} // namespace

mir::ManagedAssembly emit(const machine::Module& module, const hir::Module& hir, const Subtarget& cpu,
                          const CompilerOptions& options, Diagnostics& diagnostics, native::DebugInfo* debug) {
    return Emitter::run(module, cpu, [&](const Subtarget& selected) {
        return Emitter(hir, selected, options, diagnostics, debug, facts());
    });
}

} // namespace cross::arm
