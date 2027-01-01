// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/interfaces.hpp"
#include "target/aarch64/emission.hpp"

#include "backend/native/function_emitter.hpp"
#include "backend/native/tls.hpp"
#include "target/aarch64/final_words.hpp"
#include "target/aarch64/frame.hpp"
#include "target/aarch64/abi.hpp"
#include "target/aarch64/assembler.hpp"
#include "target/aarch64/instructions.hpp"
#include "target/aarch64/jump_tables.hpp"
#include "target/aarch64/machine.hpp"
#include "target/assembly_format.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <string>
#include <unordered_map>

namespace cross::aarch64 {
namespace {

using machine::Instruction;
using machine::Register;

constexpr std::uint64_t low_mask(unsigned bits) {
    return bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1U;
}

// The floating instructions that write their first operand, for the
// write audit.
constexpr std::string_view floating_first_def[] = {
    "fmov", "fadd", "fsub", "fmul", "fdiv", "fneg", "fabs", "fsqrt", "fminnm", "fmaxnm",
    "fmadd", "fmsub", "fnmsub", "fcsel", "fcvt", "scvtf", "ucvtf", "fcvtzs", "fcvtzu"};

// The decimal spelling of the floating value with `bits_value` (32 or 64
// bits), an fmov immediate: exact, with a fraction point.
std::string floating_text(std::uint64_t bits_value, unsigned bits) {
    const double number =
        bits == 32 ? static_cast<double>(std::bit_cast<float>(static_cast<std::uint32_t>(bits_value)))
                   : std::bit_cast<double>(bits_value);
    char buffer[32];
    const auto end = std::to_chars(std::begin(buffer), std::end(buffer), number).ptr;
    std::string text(std::begin(buffer), end);
    if (text.find_first_of(".e") == std::string::npos) text += ".0";
    return text;
}

class Emitter final : public native::FunctionEmitter {
public:
    Emitter(const hir::Module& hir_module, const Subtarget& subtarget,
            const CompilerOptions& options, Diagnostics& diagnostics, native::DebugInfo* debug)
        : FunctionEmitter(hir_module, subtarget, options, diagnostics, debug, target_facts()) {}

private:
    // --- Operands ---

    std::string page(const machine::SymbolOperand& target, bool low, bool got = false) const {
        if (format_ == ObjectFormat::MachO)
            return symbol(target, got ? (low ? "@GOTPAGEOFF" : "@GOTPAGE") : (low ? "@PAGEOFF" : "@PAGE"));
        return (got ? (low ? ":got_lo12:" : ":got:") : (low ? ":lo12:" : "")) + symbol(target);
    }

    // The register as a value of `bits`: a w view for at most 32.
    std::string name(const Register& value, unsigned bits) {
        return register_name(physical(value), bits);
    }

    // A SIMD and floating-point register by arrangement, as v0.4s; and a
    // lane of `bits` of it, as v0.s[1].
    std::string vector(const Register& value, std::uint64_t arrangement) {
        return "v" + std::to_string(physical(value) - first_vector) + "." +
               std::string(vector_arrangements[arrangement]);
    }
    std::string lane(const Register& value, std::uint64_t bits, std::uint64_t index) {
        return "v" + std::to_string(physical(value) - first_vector) + "." + element_letter(bits) + "[" +
               std::to_string(index) + "]";
    }
    static char element_letter(std::uint64_t bits) {
        return bits == 8 ? 'b' : bits == 16 ? 'h' : bits == 32 ? 's' : 'd';
    }
    // The element bits of an arrangement.
    static unsigned element_bits(std::uint64_t arrangement) { return 8U << (arrangement / 2U); }
    std::string name(const Register& value) { return name(value, value.mode.bits); }
    std::string wide(const Register& value) { return name(value, 64); }
    std::string narrow(const Register& value) { return name(value, 32); }

    // --- Output ---

    void begin_endings(const machine::Function& f, unsigned alignment) override {
        endings_.begin(f, hir_.function(f.source), options_, alignment,
                       1U << 27, 4, "\tb\t");
    }
    native::DenseSet reserved_units(const machine::Function& function) const override {
        return allocation_register_file(subtarget_, options_, *abi_model(hir_.function(function.source).abi)).reserved;
    }

    native::DenseSet written_units(std::string_view text) override {
        const auto end = text.find(' ');
        const auto mnemonic = text.substr(0, end);
        native::DenseSet actual(zero_register + 1U);
        const auto reg_at = [&](std::size_t at) {
            while (at < text.size() && text[at] == ' ') ++at;
            const auto stop = text.find_first_of(", ].", at);
            return physical_register(text.substr(at, stop == std::string_view::npos ? stop : stop - at));
        };
        constexpr std::string_view first_def[] = {
            "mov", "movz", "movn", "movk", "adr", "adrp", "mrs", "add", "sub", "neg", "mul", "madd", "msub",
            "smulh", "umulh", "smull", "umull", "smaddl", "umaddl", "smsubl", "umsubl",
            "sdiv", "udiv", "and", "orr", "eor", "bic", "orn", "eon", "mvn", "lsl", "lsr", "asr",
            "lslv", "lsrv", "asrv", "ror", "rorv", "bfi", "bfxil", "ubfiz", "ubfx", "sbfx", "clz", "rbit", "rev", "rev16",
            "sxtb", "sxth", "sxtw", "uxtb", "uxth", "cset", "csetm", "csel", "csinc", "cinc", "csneg", "csinv", "ldr",
            "ldrb", "ldrsb", "ldrh", "ldrsh", "ldrsw", "ldur", "ldurb", "ldursb", "ldurh", "ldursh",
            "ldursw", "ldar", "ldarb", "ldarh", "ldxr", "ldxrb", "ldxrh", "ldaxr", "ldaxrb", "ldaxrh",
            "stxr", "stxrb", "stxrh", "stlxr", "stlxrb", "stlxrh", "stxp", "stlxp"};
        constexpr std::string_view no_def[] = {"str", "strb", "strh", "stur", "sturb", "sturh", "stp", "ret", "eret", "b", "br", "brk", "nop", "stlr", "stlrb", "stlrh", "clrex", "dmb", "cbz", "cbnz", "tbz", "tbnz"};
        constexpr std::string_view vector_first_def[] = {
            "ext", "tbl", "uzp1", "uzp2", "zip1", "zip2", "trn1", "trn2", "rev64", "rev32", "cnt", "dup", "movi", "ins", "umov", "not",
            "cmeq", "cmgt", "cmge", "cmhi", "cmhs", "cmle", "cmlt",
            "sshl", "ushl", "shl", "sshr", "ushr", "addp", "umaxp", "addv", "faddp", "fcmeq", "fcmgt",
            "fcmge", "fcmle", "fcmlt", "uxtl", "sxtl", "xtn", "fcvtl", "fcvtn", "bsl", "bit", "bif",
            "fmla", "fmls", "ld1", "ld1r", "cmtst", "mla", "mls",
            "smull", "umull", "smlal", "umlal", "smlsl", "umlsl", "uminv", "umaxv", "sminv", "smaxv",
            "smull2", "umull2", "smlal2", "umlal2", "uxtl2", "sxtl2",
            "uaddlp", "saddlp", "sadalp", "uadalp", "shrn", "shrn2", "rshrn", "rshrn2",
            "sqxtn", "sqxtn2", "sqxtun", "sqxtun2", "uqxtn", "uqxtn2",
            "urhadd", "uqadd", "sabd", "uabd",
            "uminp", "sminp", "smaxp", "umin", "umax", "smin", "smax"};
        if (std::find(std::begin(vector_first_def), std::end(vector_first_def), mnemonic) !=
            std::end(vector_first_def)) {
            if (auto unit = reg_at(end + 1 + (text.substr(end + 1).starts_with('{') ? 1U : 0U))) {
                actual.insert(*unit);
            }
        } else if (mnemonic == "ld2" || mnemonic == "ld3" || mnemonic == "ld4") {
            if (auto unit = reg_at(text.find('{') + 1)) {
                for (unsigned i = 0; i < static_cast<unsigned>(mnemonic[2] - '0'); ++i)
                    actual.insert(first_vector + (*unit - first_vector + i) % 32);
            }
        } else if (mnemonic.starts_with("casp") || mnemonic == "ldxp" || mnemonic == "ldaxp") {
            if (auto unit = reg_at(end + 1)) actual.insert(*unit);
            if (auto unit = reg_at(text.find(',') + 1)) actual.insert(*unit);
        } else if (mnemonic.starts_with("cas")) {
            if (auto unit = reg_at(end + 1)) actual.insert(*unit);
        } else if (mnemonic.starts_with("swp") || mnemonic.starts_with("ldadd") ||
                   mnemonic.starts_with("ldclr") || mnemonic.starts_with("ldeor") ||
                   mnemonic.starts_with("ldset")) {
            if (auto unit = reg_at(text.find(',') + 1)) actual.insert(*unit);
        } else if (mnemonic == "st1" || mnemonic == "st2" || mnemonic == "st3" || mnemonic == "st4") {
        } else if (std::find(std::begin(first_def), std::end(first_def), mnemonic) != std::end(first_def) ||
                   mnemonic == "ldp" || mnemonic == "ldpsw") {
            if (auto unit = reg_at(end + 1)) actual.insert(*unit);
            if (mnemonic.starts_with("ldp")) if (auto unit = reg_at(text.find(',') + 1)) actual.insert(*unit);
        } else if (mnemonic == "adds" || mnemonic == "subs" || mnemonic == "adcs" || mnemonic == "sbcs" ||
                   mnemonic == "ands" || mnemonic == "bics") {
            if (auto unit = reg_at(end + 1)) actual.insert(*unit);
            actual.insert(flags);
        } else if (mnemonic == "cmp" || mnemonic == "cmn" || mnemonic == "tst" || mnemonic == "fcmp" ||
                   mnemonic == "fcmpe" || mnemonic == "fccmp" || mnemonic == "fccmpe" || mnemonic == "ccmp" ||
                   mnemonic == "ccmn") actual.insert(flags);
        else if (std::find(std::begin(floating_first_def), std::end(floating_first_def), mnemonic) !=
                 std::end(floating_first_def)) {
            if (auto unit = reg_at(end + 1)) actual.insert(*unit);
        }
        else if (mnemonic == "bl" || mnemonic == "blr") actual.insert(link_register);
        else if (!mnemonic.starts_with("b.") && std::find(std::begin(no_def), std::end(no_def), mnemonic) == std::end(no_def)) {
            diagnostics_.error(emitted_->location, "AArch64 write audit has no effects for '" + std::string(mnemonic) + "'");
        }
        if (text.ends_with('!') || text.find("],") != std::string_view::npos) {
            if (auto unit = reg_at(text.find('[') + 1)) actual.insert(*unit);
        }
        return actual;
    }

    // Prints a load or store whose address starts at operand `first`.
    void memory(const Instruction& instruction, std::string_view scaled,
                std::string_view unscaled, const std::string& data, std::size_t first,
                unsigned bytes) {
        const auto& address = instruction.operands[first];
        const auto print = [&](std::string_view mnemonic, const std::string& operand) {
            line(std::string(mnemonic) + ' ' + data + ", " + operand);
        };
        const auto immediate = [&](const std::string& base, std::int64_t offset) {
            if (offset == 0) {
                print(scaled, "[" + base + "]");
            } else if (offset > 0 && offset % bytes == 0 && offset / bytes <= 4095) {
                print(scaled, "[" + base + ", #" + std::to_string(offset) + "]");
            } else if (offset >= -256 && offset <= 255) {
                print(unscaled, "[" + base + ", #" + std::to_string(offset) + "]");
            } else {
                return false;
            }
            return true;
        };
        if (const auto* frame = std::get_if<machine::FrameAddressOperand>(&address)) {
            if (!immediate(wide(frame->base), frame->offset)) {
                diagnostics_.error(instruction.location, "internal error: AArch64 memory offset out of range");
            }
            return;
        }
        const auto base = wide(register_at(instruction, first));
        const auto& second = instruction.operands[first + 1];
        // A post-indexed access adds its amount to the base after it, a
        // pre-indexed one before it.
        if (instruction.operands.size() > first + 2 && std::holds_alternative<machine::ImmediateOperand>(second)) {
            print(scaled, writeback(instruction, base, first));
            return;
        }
        if (const auto* offset = std::get_if<machine::ImmediateOperand>(&second)) {
            if (!immediate(base, static_cast<std::int64_t>(offset->value))) {
                diagnostics_.error(instruction.location,
                                   "internal error: AArch64 memory offset out of range");
            }
            return;
        }
        if (const auto* index = std::get_if<machine::RegisterOperand>(&second)) {
            const auto shift = immediate_at(instruction, first + 2);
            // A w index register that the access zero- or sign-extends.
            const auto extend = instruction.operands.size() > first + 3 ? immediate_at(instruction, first + 3) : 0U;
            if (extend != 0) {
                print(scaled, "[" + base + ", " + narrow(index->value) + (extend == 2 ? ", sxtw" : ", uxtw") +
                                  (shift != 0 ? " #" + std::to_string(shift) : "") + "]");
                return;
            }
            print(scaled, "[" + base + ", " + wide(index->value) +
                              (shift != 0 ? ", lsl #" + std::to_string(shift) : "") + "]");
            return;
        }
        const auto& target = std::get<machine::SymbolOperand>(second);
        print(scaled, "[" + base + ", " + page(target, true) + "]");
    }

    // The address of a writeback access whose base and immediates start at
    // operand `first`: [base], #amount after it, [base, #amount]! before.
    std::string writeback(const Instruction& instruction, const std::string& base, std::size_t first) {
        const auto offset = static_cast<std::int64_t>(immediate_at(instruction, first + 1));
        const auto amount = std::to_string(static_cast<std::int64_t>(immediate_at(instruction, first + 2)));
        return offset == 0 ? "[" + base + "], #" + amount : "[" + base + ", #" + amount + "]!";
    }

    // Prints a pair of loads or stores of `data` whose address starts at
    // operand `first`: a frame slot, or a base, an offset, and an amount.
    void pair(const Instruction& instruction, std::string_view mnemonic, const std::string& data,
              std::size_t first) {
        const auto& address = instruction.operands[first];
        std::string text;
        if (const auto* frame = std::get_if<machine::FrameAddressOperand>(&address)) {
            text = "[" + wide(frame->base) +
                   (frame->offset != 0 ? ", #" + std::to_string(frame->offset) : "") + "]";
        } else if (instruction.operands.size() > first + 2) {
            text = writeback(instruction, wide(register_at(instruction, first)), first);
        } else {
            const auto offset = static_cast<std::int64_t>(immediate_at(instruction, first + 1));
            text = "[" + wide(register_at(instruction, first)) +
                   (offset != 0 ? ", #" + std::to_string(offset) : "") + "]";
        }
        line(std::string(mnemonic) + ' ' + data + ", " + text);
    }

    // --- Instructions ---

    void emit_builtin(const Instruction& instruction) {
        const auto& form = instruction_form(subtarget_.target(),
            {static_cast<std::uint32_t>(immediate_at(instruction, 0))});
        std::string text(form.assembly_mnemonic);
        bool first = true;
        const auto append = [&](std::string_view operand) {
            text += first ? " " : ", ";
            text += operand;
            first = false;
        };
        for (std::size_t index = 0; index <= form.operands.size(); ++index) {
            for (const auto& literal : form.assembly_literals)
                if (literal.position == index) append(literal.text);
            if (index == form.operands.size()) break;
            const auto& field = form.operands[index];
            const auto& operand = instruction.operands[index + 1];
            if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand)) {
                append(field.allow_memory ? "[" + wide(reg->value) + "]"
                                          : name(reg->value, field.value_bits));
            } else if (const auto* label = std::get_if<machine::SymbolOperand>(&operand)) {
                append(symbol(*label));
            } else {
                const auto number = std::get<machine::ImmediateOperand>(operand).value;
                if (static_cast<OperandTypeId>(field.operand_type) == OperandTypeId::SystemRegister) {
                    append("s" + std::to_string(number >> 14) + "_" + std::to_string((number >> 11) & 7) +
                           "_c" + std::to_string((number >> 7) & 15) + "_c" + std::to_string((number >> 3) & 15) +
                           "_" + std::to_string(number & 7));
                } else append("#" + std::to_string(static_cast<std::int64_t>(number)));
            }
        }
        // The selected registry form provides the operand effects.
        line(text, false);
    }

    void emit_target(const Instruction& instruction) override {
        const auto opcode = decode_opcode(instruction.opcode);
        const auto def = [&](unsigned bits) { return name(instruction.defs.front(), bits); };
        const auto width = instruction.defs.empty()
                               ? 32U
                               : (instruction.defs.front().mode.bits > 32 ? 64U : 32U);
        const auto operand = [&](std::size_t index, unsigned bits) {
            return name(register_at(instruction, index), bits);
        };
        // Two registers, the second shifted when a kind and an amount follow.
        const auto three = [&](std::string_view mnemonic) {
            static constexpr std::string_view shifts[] = {"lsl", "lsr", "asr", "ror"};
            line(std::string(mnemonic) + ' ' + def(width) + ", " + operand(0, width) + ", " +
                 operand(1, width) +
                 (instruction.operands.size() > 2
                      ? ", " + std::string(shifts[immediate_at(instruction, 2)]) + " #" +
                            std::to_string(immediate_at(instruction, 3))
                      : std::string{}));
        };
        const auto with_immediate = [&](std::string_view mnemonic, bool logical) {
            const auto value = immediate_at(instruction, 1) & low_mask(width);
            line(std::string(mnemonic) + ' ' + def(width) + ", " + operand(0, width) + ", #" +
                 (logical ? hex(value) : std::to_string(value)));
        };
        const auto two = [&](std::string_view mnemonic, unsigned to, unsigned from) {
            line(std::string(mnemonic) + ' ' + def(to) + ", " + operand(0, from));
        };
        const auto condition = [&](std::size_t index) {
            return std::string(
                condition_name(static_cast<Condition>(immediate_at(instruction, index))));
        };
        // A floating operation of `sources` registers at the result's width.
        const auto floating = [&](std::string_view mnemonic, std::size_t sources) {
            auto text = std::string(mnemonic) + ' ' + def(width);
            for (std::size_t index = 0; index < sources; ++index) text += ", " + operand(index, width);
            line(text);
        };
        // A vector operation of `sources` registers, all by the arrangement
        // that its last immediate gives, and an operand text after them.
        const auto lanes = [&](std::string_view mnemonic, std::size_t sources, std::string_view rest = {}) {
            const auto arrangement = immediate_at(instruction, instruction.operands.size() - 1);
            auto text = std::string(mnemonic) + ' ' + vector(instruction.defs.front(), arrangement);
            for (std::size_t index = 0; index < sources; ++index) {
                text += ", " + vector(register_at(instruction, index), arrangement);
            }
            line(text + std::string(rest));
        };
        // Widening and narrowing by the result's arrangement: the source has
        // the same lanes of half or twice the bits.
        const auto resize = [&](std::string_view mnemonic, int source_offset) {
            const auto arrangement = immediate_at(instruction, 1);
            line(std::string(mnemonic) + ' ' + vector(instruction.defs.front(), arrangement) + ", " +
                 vector(register_at(instruction, 0),
                        static_cast<std::uint64_t>(static_cast<int>(arrangement) + source_offset)));
        };
        switch (opcode) {
        case Opcode::None:
        case Opcode::DebugAnchor: return;
        case Opcode::Builtin: emit_builtin(instruction); return;
        case Opcode::DebugExit: leave_locations(); return;
        case Opcode::VlaStart:
            vla_starts_.emplace(immediate_at(instruction, 0), emitted_instructions_);
            return;
        case Opcode::FrameProbeBegin: {
            if (cfi_ && cfi_state_.cfa_register == stack_pointer) {
                auto anchored = cfi_state_;
                anchored.cfa_register = dwarf_register(register_at(instruction, 0).id);
                anchored.cfa_offset = anchored.stack_offset + static_cast<std::int64_t>(immediate_at(instruction, 1));
                cfi_frame_.transition(out_, cfi_state_, anchored);
            }
            out_ << local_label(stack_probe_label_bit) << ":\n";
            return;
        }
        case Opcode::LocalLabel:
            out_ << branch_target(instruction.operands[0]) << ":\n";
            return;
        case Opcode::Mov: two("mov", width, width); return;
        case Opcode::Fmov: two("fmov", width, width); return;
        case Opcode::Movz:
        case Opcode::Movn:
        case Opcode::Movk: {
            const auto value = immediate_at(instruction, 0);
            const auto shift = immediate_at(instruction, 1);
            line(std::string(opcode == Opcode::Movz ? "movz " : opcode == Opcode::Movn ? "movn " : "movk ") +
                 def(width) + ", #" + (value != 0 || opcode == Opcode::Movk ? hex(value) : "0") +
                 (shift ? ", lsl #" + std::to_string(shift) : ""));
            return;
        }
        case Opcode::B: line("b " + branch_target(instruction.operands[0])); return;
        case Opcode::Bl: line("bl " + branch_target(instruction.operands[0])); return;
        case Opcode::Br: line("br " + operand(0, 64)); return;
        case Opcode::Blr: line("blr " + operand(0, 64)); return;
        case Opcode::Ret:
            if (interrupt_) {
                exception_state(true);
                line("eret");
            } else line("ret");
            return;
        case Opcode::ReleaseArguments: {
            const auto bytes = immediate_at(instruction, 0);
            line("add sp, sp, #" + std::to_string(bytes));
            if (cfi_) {
                machine::FrameEffect effect;
                effect.operation = machine::FrameOperation::AdjustStack;
                effect.base = gpr(stack_pointer, 64);
                effect.stack_delta = static_cast<std::int32_t>(bytes);
                cfi_frame_.transition(out_, cfi_state_, cfi_frame_.after(cfi_state_, effect));
            }
            return;
        }
        case Opcode::BCond: {
            const auto code = static_cast<Condition>(immediate_at(instruction, 0));
            const auto& target = instruction.operands[1];
            const auto mnemonic = std::holds_alternative<machine::ImmediateOperand>(target)
                ? "b." + std::string(condition_name(code)) : std::string(branch_mnemonic(code));
            line(mnemonic + ' ' + branch_target(target));
            return;
        }
        case Opcode::Cbz:
        case Opcode::Cbnz:
            line(std::string(opcode == Opcode::Cbz ? "cbz " : "cbnz ") + name(register_at(instruction, 0)) +
                 ", " + branch_target(instruction.operands[1]));
            return;
        case Opcode::Tbz:
        case Opcode::Tbnz:
            line(std::string(opcode == Opcode::Tbz ? "tbz " : "tbnz ") + name(register_at(instruction, 0)) +
                 ", #" + std::to_string(immediate_at(instruction, 1)) + ", " +
                 branch_target(instruction.operands[2]));
            return;
        case Opcode::PatchLoad: {
            const auto bits = instruction.patch->field_bits;
            const auto mnemonic = bits == 8 ? "ldrb " : bits == 16 ? "ldrh " : "ldr ";
            line(std::string(mnemonic) + def(width) + ", [" + operand(0, 64) + "]");
            patch_cells_.try_emplace(instruction.patch->identity, &instruction);
            return;
        }
        case Opcode::MovzAddress:
        case Opcode::MovkAddress: {
            static constexpr std::string_view modifiers[]{":abs_g0_nc:", ":abs_g1_nc:", ":abs_g2_nc:", ":abs_g3:"};
            const auto& address = instruction.operands[0];
            const auto label = std::holds_alternative<machine::LiteralPoolOperand>(address)
                ? literal(address) : branch_target(address);
            line(std::string(opcode == Opcode::MovzAddress ? "movz " : "movk ") + def(64) + ", " +
                 std::string(modifiers[immediate_at(instruction, 1)]) + label);
            return;
        }
        case Opcode::LoadGotLiteral:
        case Opcode::LoadTprelLiteral:
            line("ldr " + def(64) + (opcode == Opcode::LoadGotLiteral ? ", :got:" : ", :gottprel:") +
                 symbol(std::get<machine::SymbolOperand>(instruction.operands[0])));
            return;
        case Opcode::PoolLoadLiteral:
            line("ldr " + def(instruction.defs.front().mode.bits) + ", " + literal(instruction.operands[0]));
            return;
        case Opcode::Adrp:
            line("adrp " + def(64) + ", " +
                 page(std::get<machine::SymbolOperand>(instruction.operands[0]), false));
            return;
        case Opcode::AdrpGot:
            line("adrp " + def(64) + ", " +
                 page(std::get<machine::SymbolOperand>(instruction.operands[0]), false, true));
            return;
        case Opcode::AddLow:
            line("add " + def(64) + ", " + operand(0, 64) + ", " +
                 page(std::get<machine::SymbolOperand>(instruction.operands[1]), true));
            return;
        case Opcode::LoadGot:
            line("ldr " + def(64) + ", [" + operand(0, 64) + ", " +
                 page(std::get<machine::SymbolOperand>(instruction.operands[1]), true, true) + "]");
            return;
        case Opcode::AdrpTlsDescriptor:
        case Opcode::LoadTlsDescriptor:
        case Opcode::AddTlsDescriptor:
        case Opcode::CallTlsDescriptor: {
            auto reference = std::get<machine::SymbolOperand>(instruction.operands.front());
            if (format_ == ObjectFormat::MachO) {
                const auto target = symbol(reference);
                if (opcode == Opcode::AdrpTlsDescriptor) line("adrp x0, " + target + "@TLVPPAGE");
                else if (opcode == Opcode::LoadTlsDescriptor) line("ldr x0, [x0, " + target + "@TLVPPAGEOFF]");
                else line("blr x1");
                return;
            }
            const auto& object = hir_.object(*reference.object);
            if (native::needs_local_tls_alias(object, options_)) reference.name = native::local_tls_alias(object);
            const auto target = symbol(reference);
            if (opcode == Opcode::AdrpTlsDescriptor) line("adrp x0, :tlsdesc:" + target);
            else if (opcode == Opcode::LoadTlsDescriptor) line("ldr x1, [x0, :tlsdesc_lo12:" + target + "]");
            else if (opcode == Opcode::AddTlsDescriptor) line("add x0, x0, :tlsdesc_lo12:" + target);
            else {
                line(".reloc ., R_AARCH64_TLSDESC_CALL, " + target, false);
                line("blr x1");
            }
            return;
        }
        case Opcode::ReadThreadPointer:
            line("mrs " + def(64) + ", tpidr_el0");
            return;
        case Opcode::AddTprelHigh:
        case Opcode::AddTprelLow:
            line("add " + def(64) + ", " + operand(0, 64) +
                 (opcode == Opcode::AddTprelHigh ? ", :tprel_hi12:" : ", :tprel_lo12_nc:") +
                 symbol(std::get<machine::SymbolOperand>(instruction.operands[1])));
            return;
        case Opcode::AdrpTprelGot:
            line("adrp " + def(64) + ", :gottprel:" +
                 symbol(std::get<machine::SymbolOperand>(instruction.operands[0])));
            return;
        case Opcode::LoadTprelGot:
            line("ldr " + def(64) + ", [" + operand(0, 64) + ", :gottprel_lo12:" +
                 symbol(std::get<machine::SymbolOperand>(instruction.operands[1])) + "]");
            return;
        case Opcode::Adr:
            line("adr " + def(64) + ", " +
                 branch_target(instruction.operands[0]));
            return;
        case Opcode::JumpTableAnchor: {
            const auto& table = std::get<machine::SymbolOperand>(instruction.operands[0]);
            const auto& layout = compact_tables_[*table.jump_table];
            auto anchor = layout.anchor ? block_label(*layout.anchor) : symbol(table) + ".base";
            if (!layout.anchor) out_ << anchor << ":\n";
            line("adr " + def(64) + ", " + anchor);
            return;
        }
        case Opcode::JumpTableLoad: {
            const auto& table = std::get<machine::SymbolOperand>(instruction.operands[3]);
            const auto& layout = compact_tables_[*table.jump_table];
            const auto* mnemonic = layout.load == Opcode::LoadU8 ? "ldrb" :
                layout.load == Opcode::LoadU16 ? "ldrh" : "ldrsw";
            const auto index = register_at(instruction, 1);
            const auto shift = std::countr_zero(layout.bytes);
            const auto modifier = index.mode.bits <= 32 ? ", uxtw" : shift ? ", lsl" : "";
            line(std::string(mnemonic) + " " + def(layout.bytes == 4 ? 64 : 32) + ", [" +
                 operand(0, 64) + ", " + operand(1, index.mode.bits <= 32 ? 32 : 64) + modifier +
                 (shift ? " #" + std::to_string(shift) : "") + "]");
            return;
        }
        case Opcode::Adds: three("adds"); return;
        case Opcode::Subs: three("subs"); return;
        case Opcode::Adcs: three("adcs"); return;
        case Opcode::Sbcs: three("sbcs"); return;
        case Opcode::AddsImmediate: with_immediate("adds", false); return;
        case Opcode::SubsImmediate: with_immediate("subs", false); return;
        case Opcode::Ands: three("ands"); return;
        case Opcode::AndsImmediate: with_immediate("ands", true); return;
        case Opcode::Bics: three("bics"); return;
        case Opcode::Add: three("add"); return;
        case Opcode::Sub: three("sub"); return;
        case Opcode::Mul: three("mul"); return;
        case Opcode::Smulh: three("smulh"); return;
        case Opcode::Umulh:
            // A known-word quotient can keep a word-sized allocation.
            line("umulh " + def(64) + ", " + operand(0, 64) + ", " + operand(1, 64));
            return;
        case Opcode::Sdiv: three("sdiv"); return;
        case Opcode::Udiv: three("udiv"); return;
        case Opcode::And: three("and"); return;
        case Opcode::Orr: three("orr"); return;
        case Opcode::Eor: three("eor"); return;
        case Opcode::Bic: three("bic"); return;
        case Opcode::Orn: three("orn"); return;
        case Opcode::Eon: three("eon"); return;
        case Opcode::Lslv: three("lslv"); return;
        case Opcode::Lsrv: three("lsrv"); return;
        case Opcode::Asrv: three("asrv"); return;
        case Opcode::AddImmediate: with_immediate("add", false); return;
        case Opcode::SubImmediate: with_immediate("sub", false); return;
        case Opcode::AndImmediate: with_immediate("and", true); return;
        case Opcode::OrrImmediate: with_immediate("orr", true); return;
        case Opcode::EorImmediate: with_immediate("eor", true); return;
        case Opcode::LslImmediate: with_immediate("lsl", false); return;
        case Opcode::RorImmediate: with_immediate("ror", false); return;
        case Opcode::Rorv: three("rorv"); return;
        case Opcode::Clz:
        case Opcode::Rbit:
        case Opcode::Rev: {
            // At the operand's width; a count fits the result's.
            const auto bits = register_at(instruction, 0).mode.bits > 32 ? 64U : 32U;
            line(std::string(opcode == Opcode::Clz ? "clz " : opcode == Opcode::Rbit ? "rbit "
                                                                                      : "rev ") +
                 def(bits) + ", " + operand(0, bits));
            return;
        }
        case Opcode::Rev16: two("rev16", width, width); return;
        case Opcode::Bfi:
        case Opcode::Bfxil:
            line((opcode == Opcode::Bfi ? "bfi " : "bfxil ") + def(width) + ", " + operand(1, width) + ", #" +
                 std::to_string(immediate_at(instruction, 2)) + ", #" +
                 std::to_string(immediate_at(instruction, 3)));
            return;
        case Opcode::Ubfx:
        case Opcode::Sbfx:
        case Opcode::Ubfiz:
            line(std::string(opcode == Opcode::Ubfiz ? "ubfiz " : opcode == Opcode::Ubfx ? "ubfx " : "sbfx ") + def(width) + ", " +
                 operand(0, width) + ", #" + std::to_string(immediate_at(instruction, 1)) + ", #" +
                 std::to_string(immediate_at(instruction, 2)));
            return;
        case Opcode::LsrImmediate: with_immediate("lsr", false); return;
        case Opcode::AsrImmediate: with_immediate("asr", false); return;
        case Opcode::AddShifted: {
            const auto shift = immediate_at(instruction, 2);
            line("add " + def(width) + ", " + operand(0, width) + ", " + operand(1, width) +
                 (shift != 0 ? ", lsl #" + std::to_string(shift) : ""));
            return;
        }
        case Opcode::AddExtended:
        case Opcode::SubExtended: {
            static constexpr const char* names[] = {"uxtb", "uxth", "uxtw", "sxtb", "sxth", "sxtw"};
            const auto shift = immediate_at(instruction, 2);
            line(std::string(opcode == Opcode::AddExtended ? "add " : "sub ") + def(width) + ", " +
                 operand(0, width) + ", " + operand(1, 32) + ", " + names[immediate_at(instruction, 3)] +
                 (shift != 0 ? " #" + std::to_string(shift) : ""));
            return;
        }
        case Opcode::Neg: two("neg", width, width); return;
        case Opcode::Mvn: two("mvn", width, width); return;
        case Opcode::Madd:
        case Opcode::Msub:
            line(std::string(opcode == Opcode::Madd ? "madd " : "msub ") + def(width) + ", " +
                 operand(0, width) + ", " + operand(1, width) + ", " + operand(2, width));
            return;
        case Opcode::Smull:
        case Opcode::Umull:
            line(std::string(opcode == Opcode::Smull ? "smull " : "umull ") + def(64) + ", " +
                 operand(0, 32) + ", " + operand(1, 32));
            return;
        case Opcode::Smaddl:
        case Opcode::Umaddl:
        case Opcode::Smsubl:
        case Opcode::Umsubl: {
            const auto* mnemonic = opcode == Opcode::Smaddl   ? "smaddl "
                                   : opcode == Opcode::Umaddl ? "umaddl "
                                   : opcode == Opcode::Smsubl ? "smsubl "
                                                              : "umsubl ";
            line(mnemonic + def(64) + ", " + operand(0, 32) + ", " + operand(1, 32) + ", " + operand(2, 64));
            return;
        }
        case Opcode::Sxtb: two("sxtb", width, 32); return;
        case Opcode::Sxth: two("sxth", width, 32); return;
        case Opcode::Sxtw: two("sxtw", 64, 32); return;
        case Opcode::Uxtb: two("uxtb", 32, 32); return;
        case Opcode::Uxth: two("uxth", 32, 32); return;
        case Opcode::Uxtw: two("mov", 32, 32); return;
        case Opcode::Cmp:
        case Opcode::Cmn:
        case Opcode::Tst: {
            const auto bits = register_at(instruction, 0).mode.bits > 32 ? 64U : 32U;
            std::string rhs = operand(1, bits);
            if (instruction.operands.size() == 4) {
                static constexpr const char* names[] = {"uxtb", "uxth", "uxtw", "sxtb", "sxth", "sxtw"};
                rhs = operand(1, 32) + ", " + names[immediate_at(instruction, 3)];
            }
            line(std::string(opcode == Opcode::Cmp ? "cmp " : opcode == Opcode::Cmn ? "cmn " : "tst ") +
                 operand(0, bits) + ", " + rhs);
            return;
        }
        case Opcode::CmpImmediate:
        case Opcode::CmnImmediate: {
            const auto bits = register_at(instruction, 0).mode.bits > 32 ? 64U : 32U;
            line(std::string(opcode == Opcode::CmpImmediate ? "cmp " : "cmn ") +
                 operand(0, bits) + ", #" + std::to_string(immediate_at(instruction, 1)));
            return;
        }
        case Opcode::TstImmediate: {
            const auto bits = register_at(instruction, 0).mode.bits > 32 ? 64U : 32U;
            line("tst " + operand(0, bits) + ", #" + hex(immediate_at(instruction, 1)));
            return;
        }
        case Opcode::Cset: line("cset " + def(width) + ", " + condition(0)); return;
        case Opcode::Csetm: line("csetm " + def(width) + ", " + condition(0)); return;
        case Opcode::Cinc:
            line("cinc " + def(width) + ", " + operand(0, width) + ", " + condition(1));
            return;
        case Opcode::Csel:
        case Opcode::Csinc:
        case Opcode::Csneg:
        case Opcode::Csinv:
            line(std::string(opcode == Opcode::Csel    ? "csel "
                             : opcode == Opcode::Csinc ? "csinc "
                             : opcode == Opcode::Csneg ? "csneg "
                                                       : "csinv ") +
                 def(width) + ", " + operand(0, width) + ", " + operand(1, width) + ", " + condition(2));
            return;
        case Opcode::Ccmp:
        case Opcode::CcmpImmediate:
        case Opcode::CcmnImmediate: {
            const auto bits = register_at(instruction, 0).mode.bits > 32 ? 64U : 32U;
            const bool registers = opcode == Opcode::Ccmp;
            line(std::string(opcode == Opcode::CcmnImmediate ? "ccmn " : "ccmp ") + operand(0, bits) + ", " +
                 (registers ? operand(1, bits) : "#" + std::to_string(immediate_at(instruction, 1))) + ", #" +
                 std::to_string(immediate_at(instruction, 2)) + ", " + condition(3));
            return;
        }
        case Opcode::LoadU8: memory(instruction, "ldrb", "ldurb", def(32), 0, 1); return;
        case Opcode::LoadS8: memory(instruction, "ldrsb", "ldursb", def(width), 0, 1); return;
        case Opcode::LoadU16: memory(instruction, "ldrh", "ldurh", def(32), 0, 2); return;
        case Opcode::LoadS16: memory(instruction, "ldrsh", "ldursh", def(width), 0, 2); return;
        case Opcode::Load32: memory(instruction, "ldr", "ldur", def(32), 0, 4); return;
        case Opcode::LoadS32: memory(instruction, "ldrsw", "ldursw", def(64), 0, 4); return;
        case Opcode::Load64: memory(instruction, "ldr", "ldur", def(64), 0, 8); return;
        // A SIMD and floating-point register stores its b or h view.
        case Opcode::Store8:
        case Opcode::Store16: {
            const auto bytes = opcode == Opcode::Store8 ? 1U : 2U;
            if (vector_register(physical(register_at(instruction, 0)))) {
                memory(instruction, "str", "stur", operand(0, bytes * 8U), 1, bytes);
            } else {
                memory(instruction, bytes == 1 ? "strb" : "strh", bytes == 1 ? "sturb" : "sturh", operand(0, 32), 1,
                       bytes);
            }
            return;
        }
        case Opcode::Store32: memory(instruction, "str", "stur", operand(0, 32), 1, 4); return;
        case Opcode::Store64: memory(instruction, "str", "stur", operand(0, 64), 1, 8); return;
        case Opcode::VariadicSave128: memory(instruction, "str", "stur", operand(0, 128), 1, 16); return;
        case Opcode::LoadPair32:
        case Opcode::LoadPairS32:
        case Opcode::LoadPair64:
        case Opcode::LoadPair128: {
            const auto bits = opcode == Opcode::LoadPair32 ? 32U : opcode == Opcode::LoadPair128 ? 128U : 64U;
            pair(instruction, opcode == Opcode::LoadPairS32 ? "ldpsw" : "ldp",
                 name(instruction.defs[0], bits) + ", " + name(instruction.defs[1], bits), 0);
            return;
        }
        case Opcode::StorePair32:
        case Opcode::StorePair64:
        case Opcode::StorePair128: {
            const auto bits = opcode == Opcode::StorePair32 ? 32U : opcode == Opcode::StorePair64 ? 64U : 128U;
            pair(instruction, "stp", operand(0, bits) + ", " + operand(1, bits), 2);
            return;
        }
        case Opcode::LoadAcquire:
        case Opcode::LoadExclusive: {
            const auto bits = instruction.defs.front().mode.bits;
            const auto mnemonic = opcode == Opcode::LoadAcquire ? "ldar" :
                immediate_at(instruction, 1) ? "ldaxr" : "ldxr";
            line(std::string(mnemonic) + (bits <= 8 ? "b " : bits == 16 ? "h " : " ") +
                 def(bits > 32 ? 64 : 32) + ", [" + operand(0, 64) + "]");
            return;
        }
        case Opcode::StoreRelease:
        case Opcode::StoreExclusive: {
            const auto bits = immediate_at(instruction, 2);
            const bool exclusive = opcode == Opcode::StoreExclusive;
            const auto mnemonic = !exclusive ? "stlr" : immediate_at(instruction, 3) ? "stlxr" : "stxr";
            line(std::string(mnemonic) + (bits <= 8 ? "b " : bits == 16 ? "h " : " ") +
                 (exclusive ? def(32) + ", " : "") + operand(0, bits > 32 ? 64 : 32) +
                 ", [" + operand(1, 64) + "]");
            return;
        }
        case Opcode::LoadExclusivePair:
            line(std::string(immediate_at(instruction, 1) ? "ldaxp " : "ldxp ") +
                 def(64) + ", " + name(instruction.defs[1], 64) +
                 ", [" + operand(0, 64) + "]");
            return;
        case Opcode::StoreExclusivePair:
            line(std::string(immediate_at(instruction, 3) ? "stlxp " : "stxp ") +
                 def(32) + ", " + operand(0, 64) + ", " + operand(1, 64) +
                 ", [" + operand(2, 64) + "]");
            return;
        case Opcode::CasPair:
            line(std::string("casp") + (immediate_at(instruction, 3) ? "a" : "") +
                 (immediate_at(instruction, 4) ? "l " : " ") + def(64) + ", " +
                 name(instruction.defs[1], 64) + ", " + operand(0, 64) +
                 ", " + operand(1, 64) + ", [" + operand(2, 64) + "]");
            return;
        case Opcode::Cas:
        case Opcode::Swp:
        case Opcode::Ldadd:
        case Opcode::Ldclr:
        case Opcode::Ldeor:
        case Opcode::Ldset: {
            const auto bits = immediate_at(instruction, 2);
            const auto reg_bits = bits == 64 ? 64U : 32U;
            const auto mnemonic = opcode == Opcode::Cas ? "cas" : opcode == Opcode::Swp ? "swp" :
                                  opcode == Opcode::Ldadd ? "ldadd" : opcode == Opcode::Ldclr ? "ldclr" :
                                  opcode == Opcode::Ldeor ? "ldeor" : "ldset";
            const auto suffix = std::string(immediate_at(instruction, 3) ? "a" : "") +
                                (immediate_at(instruction, 4) ? "l" : "") +
                                (bits == 8 ? "b" : bits == 16 ? "h" : "");
            const auto input = operand(0, reg_bits);
            const auto result = def(reg_bits);
            const bool cas = opcode == Opcode::Cas;
            line(mnemonic + suffix + " " + (cas ? result : input) + ", " + (cas ? input : result) +
                 ", [" + operand(1, 64) + "]");
            return;
        }
        case Opcode::ClearExclusive: line("clrex"); return;
        case Opcode::AtomicFence:
            if (immediate_at(instruction, 0)) line(immediate_at(instruction, 0) == 1 ? "dmb ishld" : "dmb ish");
            return;
        case Opcode::Brk: line("brk #" + std::to_string(immediate_at(instruction, 0))); return;
        case Opcode::Nop: line("nop"); return;
        case Opcode::FmovImmediate:
            line("fmov " + def(width) + ", #" + floating_text(immediate_at(instruction, 0), width));
            return;
        case Opcode::FmovToGeneral:
        case Opcode::FmovFromGeneral: two("fmov", width, width); return;
        case Opcode::Fadd: floating("fadd", 2); return;
        case Opcode::Fsub: floating("fsub", 2); return;
        case Opcode::Fmul: floating("fmul", 2); return;
        case Opcode::Fdiv: floating("fdiv", 2); return;
        case Opcode::Fminnm: floating("fminnm", 2); return;
        case Opcode::Fmaxnm: floating("fmaxnm", 2); return;
        case Opcode::Fneg: floating("fneg", 1); return;
        case Opcode::Fabs: floating("fabs", 1); return;
        case Opcode::Fsqrt: floating("fsqrt", 1); return;
        case Opcode::Fmadd: floating("fmadd", 3); return;
        case Opcode::Fmsub: floating("fmsub", 3); return;
        case Opcode::Fnmsub: floating("fnmsub", 3); return;
        case Opcode::Fcmp:
        case Opcode::Fcmpe:
        case Opcode::FcmpZero:
        case Opcode::FcmpeZero: {
            const auto bits = register_at(instruction, 0).mode.bits;
            const bool signaling = opcode == Opcode::Fcmpe || opcode == Opcode::FcmpeZero;
            const bool zero = opcode == Opcode::FcmpZero || opcode == Opcode::FcmpeZero;
            line(std::string(signaling ? "fcmpe " : "fcmp ") + operand(0, bits) + ", " +
                 (zero ? std::string("#0.0") : operand(1, bits)));
            return;
        }
        case Opcode::Fccmp:
        case Opcode::Fccmpe: {
            const auto bits = register_at(instruction, 0).mode.bits;
            line(std::string(opcode == Opcode::Fccmp ? "fccmp " : "fccmpe ") + operand(0, bits) + ", " +
                 operand(1, bits) + ", #" + std::to_string(immediate_at(instruction, 2)) + ", " + condition(3));
            return;
        }
        case Opcode::Fcsel:
            line("fcsel " + def(width) + ", " + operand(0, width) + ", " + operand(1, width) + ", " +
                 condition(2));
            return;
        // Conversions name each register at its own width.
        case Opcode::Fcvt:
        case Opcode::Scvtf:
        case Opcode::Ucvtf:
        case Opcode::Fcvtzs:
        case Opcode::Fcvtzu: {
            const auto from = register_at(instruction, 0).mode.bits > 32 ? 64U : 32U;
            const auto* mnemonic = opcode == Opcode::Fcvt    ? "fcvt "
                                   : opcode == Opcode::Scvtf ? "scvtf "
                                   : opcode == Opcode::Ucvtf ? "ucvtf "
                                   : opcode == Opcode::Fcvtzs ? "fcvtzs "
                                                              : "fcvtzu ";
            line(mnemonic + def(width) + ", " + operand(0, from) +
                 (instruction.operands.size() == 2 ? ", #" + std::to_string(immediate_at(instruction, 1)) : ""));
            return;
        }
        case Opcode::VectorDup: {
            const auto arrangement = immediate_at(instruction, 1);
            line("dup " + vector(instruction.defs.front(), arrangement) + ", " +
                 operand(0, element_bits(arrangement) > 32 ? 64 : 32));
            return;
        }
        case Opcode::VectorDupLane: {
            const auto arrangement = immediate_at(instruction, 2);
            line("dup " + vector(instruction.defs.front(), arrangement) + ", " +
                 lane(register_at(instruction, 0), element_bits(arrangement), immediate_at(instruction, 1)));
            return;
        }
        case Opcode::VectorMovi:
            line("movi " + vector(instruction.defs.front(), immediate_at(instruction, 1)) + ", #" +
                 hex(immediate_at(instruction, 0)));
            return;
        case Opcode::VectorFmov: {
            const auto arrangement = immediate_at(instruction, 1);
            line("fmov " + vector(instruction.defs.front(), arrangement) + ", #" +
                 floating_text(immediate_at(instruction, 0), element_bits(arrangement)));
            return;
        }
        case Opcode::VectorInsert: {
            const auto bits = immediate_at(instruction, 3);
            line("ins " + lane(instruction.defs.front(), bits, immediate_at(instruction, 2)) + ", " +
                 operand(1, bits > 32 ? 64 : 32));
            return;
        }
        case Opcode::VectorInsertLane: {
            const auto bits = immediate_at(instruction, 4);
            line("ins " + lane(instruction.defs.front(), bits, immediate_at(instruction, 2)) + ", " +
                 lane(register_at(instruction, 1), bits, immediate_at(instruction, 3)));
            return;
        }
        case Opcode::VectorExtract: {
            const auto bits = immediate_at(instruction, 2);
            line("umov " + def(bits > 32 ? 64 : 32) + ", " +
                 lane(register_at(instruction, 0), bits, immediate_at(instruction, 1)));
            return;
        }
        case Opcode::VectorExtractLane: {
            const auto bits = immediate_at(instruction, 2);
            line("dup " + def(static_cast<unsigned>(bits)) + ", " +
                 lane(register_at(instruction, 0), bits, immediate_at(instruction, 1)));
            return;
        }
        case Opcode::VectorAdd: lanes("add", 2); return;
        case Opcode::VectorUrhadd: lanes("urhadd", 2); return;
        case Opcode::VectorUqadd: lanes("uqadd", 2); return;
        case Opcode::VectorSabd: lanes("sabd", 2); return;
        case Opcode::VectorUabd: lanes("uabd", 2); return;
        case Opcode::VectorSub: lanes("sub", 2); return;
        case Opcode::VectorMul: lanes("mul", 2); return;
        case Opcode::VectorAnd: lanes("and", 2); return;
        case Opcode::VectorBic: lanes("bic", 2); return;
        case Opcode::VectorOrr: lanes("orr", 2); return;
        case Opcode::VectorOrn: lanes("orn", 2); return;
        case Opcode::VectorEor: lanes("eor", 2); return;
        case Opcode::VectorCmeq: lanes("cmeq", 2); return;
        case Opcode::VectorCmgt: lanes("cmgt", 2); return;
        case Opcode::VectorCmge: lanes("cmge", 2); return;
        case Opcode::VectorCmhi: lanes("cmhi", 2); return;
        case Opcode::VectorCmhs: lanes("cmhs", 2); return;
        case Opcode::VectorSshl: lanes("sshl", 2); return;
        case Opcode::VectorUshl: lanes("ushl", 2); return;
        case Opcode::VectorUaddlp: resize("uaddlp", -2); return;
        case Opcode::VectorAddp: lanes("addp", 2); return;
        case Opcode::VectorUmaxp: lanes("umaxp", 2); return;
        case Opcode::VectorFadd: lanes("fadd", 2); return;
        case Opcode::VectorFsub: lanes("fsub", 2); return;
        case Opcode::VectorFmul: lanes("fmul", 2); return;
        case Opcode::VectorFdiv: lanes("fdiv", 2); return;
        case Opcode::VectorFcmeq: lanes("fcmeq", 2); return;
        case Opcode::VectorFcmge: lanes("fcmge", 2); return;
        case Opcode::VectorFcmgt: lanes("fcmgt", 2); return;
        case Opcode::VectorFaddp: lanes("faddp", 2); return;
        case Opcode::VectorNeg: lanes("neg", 1); return;
        case Opcode::VectorCnt: lanes("cnt", 1); return;
        case Opcode::VectorRbit: lanes("rbit", 1); return;
        case Opcode::VectorClz: lanes("clz", 1); return;
        case Opcode::VectorRev32: lanes("rev32", 1); return;
        case Opcode::VectorRev16: lanes("rev16", 1); return;
        case Opcode::VectorNot: lanes("not", 1); return;
        case Opcode::VectorFneg: lanes("fneg", 1); return;
        case Opcode::VectorCmeqZero: lanes("cmeq", 1, ", #0"); return;
        case Opcode::VectorCmgtZero: lanes("cmgt", 1, ", #0"); return;
        case Opcode::VectorCmgeZero: lanes("cmge", 1, ", #0"); return;
        case Opcode::VectorCmleZero: lanes("cmle", 1, ", #0"); return;
        case Opcode::VectorCmltZero: lanes("cmlt", 1, ", #0"); return;
        case Opcode::VectorFcmeqZero: lanes("fcmeq", 1, ", #0.0"); return;
        case Opcode::VectorFcmgtZero: lanes("fcmgt", 1, ", #0.0"); return;
        case Opcode::VectorFcmgeZero: lanes("fcmge", 1, ", #0.0"); return;
        case Opcode::VectorFcmleZero: lanes("fcmle", 1, ", #0.0"); return;
        case Opcode::VectorFcmltZero: lanes("fcmlt", 1, ", #0.0"); return;
        case Opcode::VectorScvtf: lanes("scvtf", 1); return;
        case Opcode::VectorUcvtf: lanes("ucvtf", 1); return;
        case Opcode::VectorFcvtzs: lanes("fcvtzs", 1); return;
        case Opcode::VectorFcvtzu: lanes("fcvtzu", 1); return;
        case Opcode::VectorShl:
        case Opcode::VectorSshr:
        case Opcode::VectorUshr:
            lanes(opcode == Opcode::VectorShl ? "shl" : opcode == Opcode::VectorSshr ? "sshr" : "ushr", 1,
                  ", #" + std::to_string(immediate_at(instruction, 1)));
            return;
        case Opcode::VectorUxtl: resize("uxtl", -3); return;
        case Opcode::VectorSxtl2: resize("sxtl2", -2); return;
        case Opcode::VectorUxtl2: resize("uxtl2", -2); return;
        case Opcode::VectorSaddlp: resize("saddlp", -2); return;
        case Opcode::VectorSadalp: case Opcode::VectorUadalp:
        case Opcode::VectorSqxtn: case Opcode::VectorSqxtn2:
        case Opcode::VectorSqxtun: case Opcode::VectorSqxtun2:
        case Opcode::VectorUqxtn: case Opcode::VectorUqxtn2:
        case Opcode::VectorShrn: case Opcode::VectorShrn2:
        case Opcode::VectorRshrn: case Opcode::VectorRshrn2: {
            const auto name = opcode_name(instruction.opcode);
            const bool add = opcode == Opcode::VectorSadalp || opcode == Opcode::VectorUadalp;
            const bool upper = name.ends_with('2');
            const auto from = add || upper ? 1U : 0U;
            const auto layout = immediate_at(instruction, from + 1);
            auto text = std::string(name.substr(name.rfind('.') + 1)) + ' ' +
                        vector(instruction.defs.front(), layout - (!add && !upper)) + ", " +
                        vector(register_at(instruction, from), add ? layout - 2 : layout + 2);
            if (instruction.operands.size() > from + 2)
                text += ", #" + std::to_string(immediate_at(instruction, from + 2));
            line(text);
            return;
        }
        case Opcode::VectorSmull: case Opcode::VectorUmull:
        case Opcode::VectorSmull2: case Opcode::VectorUmull2:
        case Opcode::VectorSmlal: case Opcode::VectorUmlal:
        case Opcode::VectorSmlal2: case Opcode::VectorUmlal2:
        case Opcode::VectorSmlsl: case Opcode::VectorUmlsl: {
            const auto name = opcode_name(instruction.opcode);
            const auto first = instruction.operands.size() - 3;
            const auto arrangement = immediate_at(instruction, first + 2);
            const auto source = arrangement - (name.ends_with('2') ? 2 : 3);
            line(std::string(name.substr(name.rfind('.') + 1)) + ' ' +
                 vector(instruction.defs.front(), arrangement) + ", " +
                 vector(register_at(instruction, first), source) + ", " +
                 vector(register_at(instruction, first + 1), source));
            return;
        }
        case Opcode::VectorSxtl: resize("sxtl", -3); return;
        case Opcode::VectorXtn: resize("xtn", 3); return;
        case Opcode::VectorFcvtl: resize("fcvtl", -3); return;
        case Opcode::VectorFcvtn: resize("fcvtn", 3); return;
        case Opcode::VectorMov: lanes("mov", 1); return;
        case Opcode::VectorBsl: lanes("bsl", 2); return;
        case Opcode::VectorBit: lanes("bit", 2); return;
        case Opcode::VectorBif: lanes("bif", 2); return;
        case Opcode::VectorCmtst: lanes("cmtst", 2); return;
        case Opcode::VectorFmla:
        case Opcode::VectorFmls:
        case Opcode::VectorMla:
        case Opcode::VectorMls: {
            const auto arrangement = immediate_at(instruction, 3);
            line(std::string(opcode == Opcode::VectorFmla   ? "fmla "
                             : opcode == Opcode::VectorFmls ? "fmls "
                             : opcode == Opcode::VectorMla  ? "mla "
                                                            : "mls ") +
                 vector(instruction.defs.front(), arrangement) + ", " +
                 vector(register_at(instruction, 1), arrangement) + ", " +
                 vector(register_at(instruction, 2), arrangement));
            return;
        }
        case Opcode::VectorTbl: {
            const auto arrangement = immediate_at(instruction, 2);
            line("tbl " + vector(instruction.defs.front(), arrangement) + ", {" +
                 vector(register_at(instruction, 0), arrangement) + "}, " +
                 vector(register_at(instruction, 1), arrangement));
            return;
        }
        case Opcode::VectorUzp1: lanes("uzp1", 2); return;
        case Opcode::VectorUzp2: lanes("uzp2", 2); return;
        case Opcode::VectorZip1: lanes("zip1", 2); return;
        case Opcode::VectorZip2: lanes("zip2", 2); return;
        case Opcode::VectorTrn1: lanes("trn1", 2); return;
        case Opcode::VectorTrn2: lanes("trn2", 2); return;
        case Opcode::VectorRev64: lanes("rev64", 1); return;
        case Opcode::VectorExt: {
            const auto bytes = immediate_at(instruction, 3);
            line("ext " + vector(instruction.defs.front(), bytes) + ", " +
                 vector(register_at(instruction, 0), bytes) + ", " + vector(register_at(instruction, 1), bytes) +
                 ", #" + std::to_string(immediate_at(instruction, 2)));
            return;
        }
        case Opcode::FmulElement:
            line("fmul " + def(width) + ", " + operand(0, width) + ", " +
                 lane(register_at(instruction, 1), width, immediate_at(instruction, 2)));
            return;
        case Opcode::VectorFmulElement:
        case Opcode::VectorFmlaElement:
        case Opcode::VectorFmlsElement: {
            const bool accumulates = opcode != Opcode::VectorFmulElement;
            const auto first = accumulates ? 1U : 0U;
            const auto arrangement = immediate_at(instruction, first + 3);
            line(std::string(opcode == Opcode::VectorFmulElement   ? "fmul "
                             : opcode == Opcode::VectorFmlaElement ? "fmla "
                                                                   : "fmls ") +
                 vector(instruction.defs.front(), arrangement) + ", " +
                 vector(register_at(instruction, first), arrangement) + ", " +
                 lane(register_at(instruction, first + 1), element_bits(arrangement),
                      immediate_at(instruction, first + 2)));
            return;
        }
        case Opcode::VectorLoadStructure:
        case Opcode::VectorStoreStructure: {
            const bool store = opcode == Opcode::VectorStoreStructure;
            const auto arrangement = instruction.operands.size() > 1 ? immediate_at(instruction, 1) : 4;
            const bool post = instruction.operands.size() == 3;
            const auto count = store ? instruction.uses.size() - 1 : instruction.defs.size() - post;
            std::string regs;
            for (unsigned i = 0; i < count; ++i) {
                if (i) regs += ", ";
                regs += vector(store ? instruction.uses[i + 1] : instruction.defs[i], arrangement);
            }
            const auto advance = post ? ", #" + std::to_string(immediate_at(instruction, 2)) : "";
            line((store ? "st" : "ld") + std::to_string(count) + " {" + regs + "}, [" + operand(0, 64) + "]" +
                 advance);
            return;
        }
        case Opcode::VectorLd1Lane:
            line("ld1 {v" + std::to_string(physical(instruction.defs.front()) - first_vector) + "." +
                 element_letter(immediate_at(instruction, 2)) + "}[" + std::to_string(immediate_at(instruction, 3)) +
                 "], [" + operand(1, 64) + "]");
            return;
        case Opcode::VectorSt1Lane:
            line("st1 {v" + std::to_string(physical(register_at(instruction, 0)) - first_vector) + "." +
                 element_letter(immediate_at(instruction, 2)) + "}[" + std::to_string(immediate_at(instruction, 3)) +
                 "], [" + operand(1, 64) + "]");
            return;
        case Opcode::VectorLd1r:
            line("ld1r {" + vector(instruction.defs.front(), immediate_at(instruction, 1)) + "}, [" +
                 operand(0, 64) + "]");
            return;
        case Opcode::VectorExtremum: {
            static constexpr std::string_view names[] = {"umin", "umax", "smin", "smax"};
            lanes(names[immediate_at(instruction, 2)], 2);
            return;
        }
        case Opcode::VectorMinMax:
        case Opcode::VectorMinMaxPair: {
            static constexpr std::string_view across[] = {"uminv", "umaxv", "sminv", "smaxv"};
            static constexpr std::string_view pairs[] = {"uminp", "umaxp", "sminp", "smaxp"};
            const bool pairwise = opcode == Opcode::VectorMinMaxPair;
            const auto kind = immediate_at(instruction, pairwise ? 2 : 1);
            const auto arrangement = immediate_at(instruction, pairwise ? 3 : 2);
            if (pairwise) {
                lanes(pairs[kind], 2);
            } else {
                line(std::string(across[kind]) + ' ' + def(element_bits(arrangement)) + ", " +
                     vector(register_at(instruction, 0), arrangement));
            }
            return;
        }
        case Opcode::PoolPage:
            line("adrp " + def(64) + ", " + literal(instruction.operands[0]) +
                 (format_ == ObjectFormat::MachO ? "@PAGE" : ""));
            return;
        case Opcode::PoolLoad:
            line("ldr " + def(std::get<machine::LiteralPoolOperand>(instruction.operands[1]).value.mode.bits) +
                 ", [" + operand(0, 64) + (format_ == ObjectFormat::MachO ? ", " + literal(instruction.operands[1]) + "@PAGEOFF"
                                                : ", :lo12:" + literal(instruction.operands[1])) + "]");
            return;
        case Opcode::LdrScalar: {
            const auto bytes = scalar_access_bytes(instruction.defs.front());
            memory(instruction, "ldr", "ldur", def(bytes * 8U), 0, bytes);
            return;
        }
        case Opcode::VectorAddv: {
            const auto arrangement = immediate_at(instruction, 1);
            line("addv " + def(element_bits(arrangement)) + ", " + vector(register_at(instruction, 0), arrangement));
            return;
        }
        case Opcode::VectorAddpScalar:
            line("addp " + def(64) + ", " + vector(register_at(instruction, 0), 7));
            return;
        case Opcode::VectorFaddpScalar: {
            const auto arrangement = immediate_at(instruction, 1);
            line("faddp " + def(element_bits(arrangement)) + ", " + vector(register_at(instruction, 0), arrangement));
            return;
        }
        case Opcode::Load128: memory(instruction, "ldr", "ldur", def(128), 0, 16); return;
        case Opcode::Store128: memory(instruction, "str", "stur", operand(0, 128), 1, 16); return;
        case Opcode::VectorLd1:
            line("ld1 {" + vector(instruction.defs.front(), immediate_at(instruction, 1)) + "}, [" +
                 operand(0, 64) + "]");
            return;
        case Opcode::VectorSt1:
            line("st1 {" + vector(register_at(instruction, 0), immediate_at(instruction, 2)) + "}, [" +
                 operand(1, 64) + "]");
            return;
        default:
            diagnostics_.error(instruction.location,
                               "internal error: AArch64 emission met opcode '" +
                                   std::string(opcode_name(instruction.opcode)) + "'");
            return;
        }
    }

    // --- Frames ---

    void emit_frame_words(const Instruction& instruction) override {
        const auto& effect = *instruction.frame_effect;
        const auto reg = [](const Register& value) { return register_name(value.id, value.mode.bits); };
        const auto opcode = decode_opcode(instruction.opcode);
        switch (opcode) {
        case Opcode::FrameAdd:
        case Opcode::FrameSub:
            line(std::string(opcode == Opcode::FrameSub ? "sub" : "add") +
                 " sp, sp, #" + std::to_string(std::abs(effect.stack_delta)));
            break;
        case Opcode::FrameProbeEnd: break;
        case Opcode::FrameMov:
            line("mov " + reg(*effect.destination) + ", " + reg(effect.base));
            break;
        case Opcode::FrameStr:
        case Opcode::FrameStp:
        case Opcode::FrameLdr:
        case Opcode::FrameLdp: {
            const bool pair = opcode == Opcode::FrameStp || opcode == Opcode::FrameLdp;
            const auto& transfers = effect.transfers;
            const auto registers = pair ? reg(transfers[0].reg) + ", " + reg(transfers[1].reg)
                                        : reg(transfers[0].reg);
            const auto* mnemonic = opcode == Opcode::FrameStp ? "stp " : opcode == Opcode::FrameStr ? "str "
                                 : opcode == Opcode::FrameLdp ? "ldp " : "ldr ";
            std::string address;
            if (effect.update == machine::FrameUpdate::BeforeMemory) {
                address = "[sp, #" + std::to_string(effect.stack_delta) + "]!";
            } else if (effect.update == machine::FrameUpdate::AfterMemory) {
                address = "[sp], #" + std::to_string(effect.stack_delta);
            } else {
                address = "[sp, #" + std::to_string(transfers[0].offset) + "]";
            }
            line(mnemonic + registers + ", " + address);
            break;
        }
        default:
            diagnostics_.error(instruction.location, "internal error: invalid AArch64 frame opcode");
            break;
        }
    }

    // The frame's own allocation loop describes the frame from its scratch
    // register until it ends.
    void adjust_frame_state(const Instruction& instruction, native::CfiState& after) const override {
        if (instruction.opcode != Opcode::FrameProbeEnd || cfi_state_.cfa_register != frame_scratch) return;
        after.cfa_register = stack_pointer;
        after.cfa_offset = after.stack_offset;
    }

    std::optional<Place> slot_place(const machine::Function& function, const machine::StackSlot& slot) const override {
        const auto at = frame_address(function, slot);
        if (at.mask_base) return std::nullopt;
        return Place{at.base, at.offset};
    }

    Place frame_base(const machine::Function& function) const override {
        const auto& frame = function.frame;
        const bool fp = frame.dynamic_stack || frame.program->body_alignment > 16;
        return {fp ? frame_pointer : stack_pointer, frame.program->stack_size - (fp ? frame.local_size : 0U)};
    }

    std::string local_label(std::uint64_t id) const override {
        if (id & stack_probe_label_bit) return own_label("probe." + std::to_string(id & ~stack_probe_label_bit));
        return own_label("vla.trap." + std::to_string(vla_starts_.at(id & ~std::uint64_t{1})) + (id & 1U ? ".done" : ""));
    }

    // --- Functions ---

    const AbiEntry* interrupt_{};
    bool save_fp_{};

    void exception_state(bool load) {
        if (!save_fp_ && !interrupt_->save_exception_state) return;
        // These pairs live above the ordinary frame, so neither dynamic
        // allocation nor frame probes can make them unreachable.
        const auto bytes = save_fp_ && interrupt_->save_exception_state ? 48 : 32;
        if (!load) {
            line("stp x16, x17, [sp, #-" + std::to_string(bytes) + "]!", false);
            if (cfi_) {
                auto state = cfi_state_;
                state.cfa_offset = state.stack_offset = bytes;
                state.saves.emplace_back(16, -bytes);
                state.saves.emplace_back(17, 8 - bytes);
                cfi_frame_.transition(out_, cfi_state_, state);
            }
        }
        const auto pair = [&](std::string first, std::string second, unsigned offset) {
            const auto address = " x16, x17, [sp, #" + std::to_string(offset) + "]";
            if (load) {
                line("ldp" + address, false);
                line("msr " + first + ", x16", false);
                line("msr " + second + ", x17", false);
            } else {
                line("mrs x16, " + first, false);
                line("mrs x17, " + second, false);
                line("stp" + address, false);
            }
        };
        if (interrupt_->save_exception_state) pair("elr_el1", "spsr_el1", 16);
        if (save_fp_) pair("fpcr", "fpsr", static_cast<unsigned>(bytes - 16));
        if (!load && std::ranges::any_of(function_->callee_saved_registers,
                [](auto r) { return r.value == 16 || r.value == 17; }))
            line("ldp x16, x17, [sp]", false);
        if (load) {
            line("ldp x16, x17, [sp], #" + std::to_string(bytes), false);
            if (cfi_) cfi_frame_.transition(out_, cfi_state_, cfi_frame_.entry());
        }
    }

    void emit_entry() override {
        if (!interrupt_) return;
        if (cfi_) out_ << ".cfi_signal_frame\n";
        exception_state(false);
    }

    void begin_function(const machine::Function& function) override {
        const auto* abi = native::interfaces::abi_model(function.abi, subtarget_.target());
        interrupt_ = abi->interrupt_return == InterruptReturn::Eret ? abi : nullptr;
        save_fp_ = interrupt_ && std::ranges::any_of(function.callee_saved_registers,
            [](auto r) { return vector_register(r.value); });
        compact_tables_ = compact_jump_table_layout(function, subtarget_, options_);
        vla_starts_.clear();
    }

    // Relative entries use byte offsets from the table or, in a compact
    // table, instruction offsets from a label in the code.
    void emit_jump_table(const machine::Function& function, std::size_t index) override {
        const auto label = own_label("jump.table." + std::to_string(index));
        const bool absolute = options_.code_model == CodeModel::Large;
        const auto& compact = compact_tables_[index];
        const bool scaled = compact.bytes != 0;
        const auto bytes = absolute ? 8U : scaled ? compact.bytes : 4U;
        if (bytes > 1) out_ << ".p2align " << std::countr_zero(bytes) << '\n';
        const bool in_text = format_ == ObjectFormat::MachO && hir_.function(function.source).mergeable;
        if (in_text) out_ << ".data_region jt" << bytes * 8 << '\n';
        out_ << label << ":\n";
        const auto base = compact.anchor ? block_label(*compact.anchor) : label + ".base";
        for (const auto entry : function.jump_tables[index].entries) {
            if (absolute) out_ << "\t.xword " << block_label(entry) << '\n';
            else if (scaled)
                out_ << (bytes == 1 ? "\t.byte (" : bytes == 2 ? "\t.hword (" : "\t.word (")
                     << block_label(entry) << '-' << base << ")/4\n";
            else out_ << "\t.word " << block_label(entry) << '-' << label << '\n';
        }
        if (in_text) out_ << ".end_data_region\n";
    }

    std::unordered_map<std::uint64_t, std::size_t> vla_starts_;
    std::vector<CompactJumpTable> compact_tables_;
};

} // namespace

mir::ManagedAssembly emit_assembly(const machine::Module& module, const hir::Module& hir_module,
                                   const Subtarget& subtarget, const CompilerOptions& options,
                                   Diagnostics& diagnostics, native::DebugInfo* debug) {
    return Emitter::run(module, subtarget, [&](const Subtarget& selected) {
        return Emitter(hir_module, selected, options, diagnostics, debug);
    });
}

} // namespace cross::aarch64
