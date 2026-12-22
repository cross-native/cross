// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/emission.hpp"
#include "backend/native/tls.hpp"

#include "backend/native/block_profile.hpp"

#include "backend/native/debug_info.hpp"
#include "backend/native/unwind_records.hpp"
#include "middle/shrink_wrap.hpp"
#include "backend/native/literal_pool.hpp"
#include "backend/native/symbols.hpp"
#include "backend/native/variable_locations.hpp"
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
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>

namespace cross::aarch64 {
namespace {

using machine::Instruction;
using machine::Register;

std::string hex(std::uint64_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << value;
    return out.str();
}

constexpr std::uint64_t low_mask(unsigned bits) {
    return bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1U;
}

AssemblySymbolVisibility assembly_visibility(hir::SymbolVisibility visibility) {
    switch (visibility) {
    case hir::SymbolVisibility::Default: return AssemblySymbolVisibility::Default;
    case hir::SymbolVisibility::Hidden: return AssemblySymbolVisibility::Hidden;
    case hir::SymbolVisibility::Protected: return AssemblySymbolVisibility::Protected;
    case hir::SymbolVisibility::Internal: return AssemblySymbolVisibility::Internal;
    }
    return AssemblySymbolVisibility::Default;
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

class Emitter {
public:
    Emitter(const hir::Module& hir_module, const Subtarget& subtarget,
            const CompilerOptions& options, Diagnostics& diagnostics, native::DebugInfo* debug)
        : hir_(hir_module), subtarget_(subtarget), options_(options), diagnostics_(diagnostics),
          debug_(debug && debug->active() ? debug : nullptr), format_(subtarget.object_format()),
          cfi_frame_(dwarf_register(stack_pointer), 0,
                     [](Register reg) { return dwarf_register(reg.id); },
                     [](unsigned reg) { return std::to_string(reg); },
                     !options.unwind_records || (debug_ && debug_->frames())) {}

    mir::ManagedAssembly run(const machine::Module& module) {
        mir::ManagedAssembly result;
        for (const auto& function : module.functions) {
            out_.str({});
            out_.clear();
            if (!emit_function(function)) continue;
            result.functions.push_back(
                {function.source, out_.str(),
                 {function.frame.program ? function.frame.program->stack_size + function.frame.program->body_alignment -
                                           function.frame.program->entry_alignment : 0U, function.frame.dynamic_stack}});
        }
        return result;
    }

private:
    // --- Operands ---

    std::uint32_t physical(const Register& value) {
        if (value.kind == machine::RegisterKind::Physical) return value.id;
        if (value.id < function_->virtual_register_assignments.size()) {
            if (const auto& assigned = function_->virtual_register_assignments[value.id]) {
                return assigned->value;
            }
        }
        diagnostics_.error(function_->location,
                           "internal error: AArch64 emission met an unallocated virtual register");
        return 0;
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

    static const Register& register_at(const Instruction& instruction, std::size_t index) {
        return std::get<machine::RegisterOperand>(instruction.operands[index]).value;
    }
    static std::uint64_t immediate_at(const Instruction& instruction, std::size_t index) {
        return std::get<machine::ImmediateOperand>(instruction.operands[index]).value;
    }

    std::string symbol(const machine::SymbolOperand& operand) const {
        auto text = assembly_symbol(format_, operand.name);
        if (needs_symbol_quotes(text)) text = '"' + text + '"';
        if (operand.addend > 0) text += '+' + std::to_string(operand.addend);
        if (operand.addend < 0) text += std::to_string(operand.addend);
        return text;
    }

    std::string block_label(machine::BlockId block) const {
        return ".Lcross.a64." + stem_ + ".bb." + std::to_string(block.value);
    }

    // --- Output ---

    void row(const Instruction& instruction) {
        if (debug_) debug_->row(out_, instruction.location, instruction.inline_site);
    }

    void check_writes(std::string_view text) {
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
            "lslv", "lsrv", "asrv", "ror", "rorv", "bfi", "ubfiz", "ubfx", "sbfx", "clz", "rbit", "rev", "rev16",
            "sxtb", "sxth", "sxtw", "uxtb", "uxth", "cset", "csetm", "csel", "csinc", "cinc", "csneg", "csinv", "ldr",
            "ldrb", "ldrsb", "ldrh", "ldrsh", "ldrsw", "ldur", "ldurb", "ldursb", "ldurh", "ldursh",
            "ldursw", "ldar", "ldarb", "ldarh", "ldxr", "ldxrb", "ldxrh", "ldaxr", "ldaxrb", "ldaxrh",
            "stxr", "stxrb", "stxrh", "stlxr", "stlxrb", "stlxrh", "stxp", "stlxp"};
        constexpr std::string_view no_def[] = {"str", "strb", "strh", "stur", "sturb", "sturh", "stp", "ret", "b", "br", "brk", "nop", "stlr", "stlrb", "stlrh", "clrex", "dmb", "cbz", "cbnz", "tbz", "tbnz"};
        constexpr std::string_view vector_first_def[] = {
            "ext", "uzp1", "uzp2", "zip1", "zip2", "trn2", "dup", "movi", "ins", "umov", "not",
            "cmeq", "cmgt", "cmge", "cmhi", "cmhs", "cmle", "cmlt",
            "sshl", "ushl", "shl", "sshr", "ushr", "addp", "umaxp", "addv", "faddp", "fcmeq", "fcmgt",
            "fcmge", "fcmle", "fcmlt", "uxtl", "sxtl", "xtn", "fcvtl", "fcvtn", "bsl", "bit", "bif",
            "fmla", "fmls", "ld1", "ld1r", "cmtst", "mla", "mls",
            "smull", "umull", "smlal", "umlal", "smlsl", "umlsl", "uminv", "umaxv", "sminv", "smaxv",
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
        } else if (mnemonic == "st1") {
        } else if (std::find(std::begin(first_def), std::end(first_def), mnemonic) != std::end(first_def) ||
                   mnemonic == "ldp" || mnemonic == "ldpsw") {
            if (auto unit = reg_at(end + 1)) actual.insert(*unit);
            if (mnemonic.starts_with("ldp")) if (auto unit = reg_at(text.find(',') + 1)) actual.insert(*unit);
        } else if (mnemonic == "adds" || mnemonic == "subs" || mnemonic == "adcs" || mnemonic == "sbcs") {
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
        actual.each([&](std::size_t unit) {
            const auto declares = [&](const std::vector<Register>& registers) {
                return std::any_of(registers.begin(), registers.end(), [&](Register reg) { return physical(reg) == unit; });
            };
            if (!audit_reserved_.contains(unit) && !declares(emitted_->defs) && !declares(emitted_->clobbers)) {
                diagnostics_.error(emitted_->location, "AArch64 emission writes undeclared register in '" + std::string(text) + "'");
            }
        });
    }

    void line(const std::string& text, bool check = true) {
        if (records_) records_->instruction(out_, cfi_state_);
        ++emitted_instructions_;
        if (audit_writes_ && check) check_writes(text);
        out_ << '\t' << text << '\n';
        if (debug_) debug_->instruction_end(out_);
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
        print(scaled, "[" + base + ", :lo12:" + symbol(target) + "]");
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

    void emit_target(const Instruction& instruction) {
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
            out_ << probe_label(0) << ":\n";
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
        case Opcode::Ret: line("ret"); return;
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
                 symbol(std::get<machine::SymbolOperand>(instruction.operands[0])));
            return;
        case Opcode::AdrpGot:
            line("adrp " + def(64) + ", :got:" +
                 symbol(std::get<machine::SymbolOperand>(instruction.operands[0])));
            return;
        case Opcode::AddLow:
            line("add " + def(64) + ", " + operand(0, 64) + ", :lo12:" +
                 symbol(std::get<machine::SymbolOperand>(instruction.operands[1])));
            return;
        case Opcode::LoadGot:
            line("ldr " + def(64) + ", [" + operand(0, 64) + ", :got_lo12:" +
                 symbol(std::get<machine::SymbolOperand>(instruction.operands[1])) + "]");
            return;
        case Opcode::AdrpTlsDescriptor:
        case Opcode::LoadTlsDescriptor:
        case Opcode::AddTlsDescriptor:
        case Opcode::CallTlsDescriptor: {
            auto reference = std::get<machine::SymbolOperand>(instruction.operands.front());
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
            line("bfi " + def(width) + ", " + operand(1, width) + ", #" +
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
        case Opcode::VectorSmull: case Opcode::VectorUmull:
        case Opcode::VectorSmlal: case Opcode::VectorUmlal:
        case Opcode::VectorSmlsl: case Opcode::VectorUmlsl: {
            const bool product = opcode == Opcode::VectorSmull || opcode == Opcode::VectorUmull;
            const unsigned first = product ? 0 : 1;
            const auto arrangement = immediate_at(instruction, first + 2);
            const auto name = opcode_name(instruction.opcode);
            line(std::string(name.substr(name.rfind('.') + 1)) + ' ' +
                 vector(instruction.defs.front(), arrangement) + ", " +
                 vector(register_at(instruction, first), arrangement - 3) + ", " +
                 vector(register_at(instruction, first + 1), arrangement - 3));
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
        case Opcode::VectorUzp1: lanes("uzp1", 2); return;
        case Opcode::VectorUzp2: lanes("uzp2", 2); return;
        case Opcode::VectorZip1: lanes("zip1", 2); return;
        case Opcode::VectorZip2: lanes("zip2", 2); return;
        case Opcode::VectorTrn2: lanes("trn2", 2); return;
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
        case Opcode::VectorLoadStructure: {
            std::string regs;
            for (auto r : instruction.defs) {
                if (!regs.empty()) regs += ", ";
                regs += vector(r, 4);
            }
            line("ld" + std::to_string(instruction.defs.size()) + " {" + regs + "}, [" + operand(0, 64) + "]");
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
            line("adrp " + def(64) + ", " + literal(instruction.operands[0]));
            return;
        case Opcode::PoolLoad:
            line("ldr " + def(std::get<machine::LiteralPoolOperand>(instruction.operands[1]).value.mode.bits) +
                 ", [" + operand(0, 64) + ", :lo12:" + literal(instruction.operands[1]) + "]");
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

    void emit_frame(const Instruction& instruction) {
        const auto* parent = emitted_;
        emitted_ = &instruction;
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
            return;
        }
        // Consecutive component restores have no rows of their own.
        // End the locations they write before the next instruction.
        if (locations_ && effect.region == machine::FrameRegion::Component &&
            effect.operation == machine::FrameOperation::Restore)
            debug_->variable_locations(out_, locations_->writing(emitting_block_, emitting_index_));
        if (cfi_) {
            auto after = cfi_frame_.after(cfi_state_, effect);
            if (opcode == Opcode::FrameProbeEnd && cfi_state_.cfa_register == frame_scratch) {
                after.cfa_register = stack_pointer;
                after.cfa_offset = after.stack_offset;
            }
            cfi_frame_.transition(out_, cfi_state_, after);
        }
        emitted_ = parent;
    }

    void leave_locations() {
        if (!locations_) return;
        debug_->variable_locations(out_, locations_->leaving(emitting_block_, emitting_index_,
            [&](unsigned reg) {
                return reg != 29 && reg != 30 && reg != 31 &&
                       std::none_of(function_->callee_saved_registers.begin(),
                                    function_->callee_saved_registers.end(),
                                    [&](machine::PhysicalRegisterId saved) {
                           return dwarf_register(saved.value) == reg;
                       });
            }));
    }

    std::string probe_label(std::uint64_t id) const {
        return ".Lcross.a64." + stem_ + ".probe." + std::to_string(id);
    }

    std::string branch_target(const machine::Operand& operand) const {
        if (const auto* block = std::get_if<machine::BlockOperand>(&operand)) return block_label(block->target);
        if (const auto* target = std::get_if<machine::SymbolOperand>(&operand)) return symbol(*target);
        const auto id = std::get<machine::ImmediateOperand>(operand).value;
        if (id & stack_probe_label_bit) return probe_label(id & ~stack_probe_label_bit);
        if (id & island_label_bit)
            return ".Lcross.a64." + stem_ + ".island." + std::to_string(id & ~island_label_bit);
        return ".Lcross.a64." + stem_ + ".vla.trap." +
               std::to_string(vla_starts_.at(id & ~std::uint64_t{1})) + (id & 1U ? ".done" : "");
    }

    // --- Functions ---

    bool emit_function(const machine::Function& function) {
        emitted_instructions_ = 0;
        function_ = &function;
        literals_.clear();
        compact_tables_ = compact_jump_table_layout(function, subtarget_, options_);
        patch_cells_.clear();
        vla_starts_.clear();
        const auto& entity = hir_.function(function.source);
        emitted_ = nullptr;
        if (audit_writes_) audit_reserved_ = allocation_register_file(subtarget_, options_, *abi_model(entity.abi)).reserved;
        stem_ = hir::label_stem(entity);
        const auto symbol_name = assembly_symbol(format_, function.symbol);
        const auto section =
            entity.section ? *entity.section
            : native::own_section(entity, options_)
                ? std::string(entity.temperature == hir::FunctionTemperature::Hot    ? ".text.hot."
                              : entity.temperature == hir::FunctionTemperature::Cold ? ".text.unlikely."
                                                                                     : ".text.") +
                      function.symbol
                : std::string(".text");
        std::string error;
        const auto directive = assembly_section_directive(
            format_,
            {section, AssemblySectionKind::Code, entity.section.has_value(),
             entity.retain || hir_.retained_code_sections.contains(section),
             entity.mergeable ? std::string_view(symbol_name) : std::string_view{}},
            error, options_.group_sections.get());
        if (!directive) {
            diagnostics_.error(function.location, error);
            return false;
        }
        out_ << *directive << '\n';
        unsigned alignment = 2;
        if (options_.function_alignment != 0) {
            alignment = static_cast<unsigned>(std::countr_zero(options_.function_alignment));
        } else if (const auto preferred = subtarget_.function_alignment();
                   preferred && options_.optimize_for != OptimizationGoal::Size &&
                   options_.optimize_for != OptimizationGoal::MinimumSize) {
            alignment = std::max(alignment, static_cast<unsigned>(std::countr_zero(*preferred)));
        }
        alignment = std::max(alignment,
                             static_cast<unsigned>(std::countr_zero(entity.minimum_alignment)));
        out_ << ".p2align " << alignment << '\n';
        const auto directives = assembly_symbol_directives(
            format_,
            {symbol_name, entity.linkage == Linkage::Global, true, entity.weak,
             assembly_visibility(entity.visibility), entity.mergeable},
            error);
        if (!directives) {
            diagnostics_.error(function.location, error);
            return false;
        }
        if (!directives->empty()) out_ << *directives << '\n';
        out_ << ".type " << symbol_name << ",@function\n" << symbol_name << ":\n";
        native::BlockProfile block_profile(format_ == ObjectFormat::Elf && !options_.profile_sample_use.empty(),
                                           true);
        const auto profile_label = ".Lcross.a64." + stem_ + ".profile";
        block_profile.begin(out_, profile_label);
        cfi_ = !entity.naked && (options_.unwind_tables || options_.asynchronous_unwind_tables ||
                (debug_ && debug_->frames())) &&
               assembly_uses_dwarf_cfi(format_);
        cfi_state_ = cfi_frame_.entry();
        cfi_body_ = cfi_state_;
        if (function.frame.program) {
            for (const auto& instruction : function.frame.program->prologue) {
                if (instruction.frame_effect)
                    cfi_body_ = cfi_frame_.after(cfi_body_, *instruction.frame_effect);
            }
        }
        if (debug_) {
            debug_->begin_function(function.source);
            debug_->parameter_layouts([&](const hir::Function& callee) -> std::optional<CallLayout> {
                const auto* abi = abi_model(callee.abi);
                auto layout = abi ? classify_function(hir_, callee, subtarget_, *abi) : std::nullopt;
                if (!layout) return {};
                return std::move(layout->call);
            }, [](const std::string& name) -> std::optional<unsigned> {
                if (const auto reg = physical_register(name)) return dwarf_register(*reg);
                return {};
            });
        }
        records_.reset();
        if (options_.unwind_records && !entity.naked) {
            records_.emplace(*options_.unwind_records, format_, diagnostics_, function.location,
                stack_pointer, link_register, [](std::string_view name) -> std::optional<unsigned> {
                    if (const auto reg = physical_register(name)) return dwarf_register(*reg);
                    return {};
                });
            records_->begin(out_, native::unwind_label_prefix(format_, entity), cfi_body_, options_.asynchronous_unwind_tables);
        }
        const bool print_cfi = cfi_ && (!records_ || (debug_ && debug_->frames()));
        if (print_cfi) out_ << ".cfi_startproc\n";
        if (function.frame.program && !function.frame.prologue_block) {
            for (const auto& instruction : function.frame.program->prologue) {
                if (debug_) debug_->row(out_, function.location);
                if (instruction.frame_effect) {
                    emit_frame(instruction);
                } else {
                    emitted_ = &instruction;
                    emit_target(instruction);
                    emitted_ = nullptr;
                }
            }
        }
        if (debug_) debug_->end_prologue();
        locations_.reset();
        if (debug_ && debug_->variables() && !function.debug_states.empty()) {
            native::VariableLocations::Target target;
            target.resolved = true;
            target.reg = [&function](machine::Register value) -> std::optional<unsigned> {
                if (value.kind == machine::RegisterKind::Physical) return dwarf_register(value.id);
                if (value.id >= function.virtual_register_assignments.size() ||
                    !function.virtual_register_assignments[value.id])
                    return std::nullopt;
                return dwarf_register(function.virtual_register_assignments[value.id]->value);
            };
            target.spill_location = [&function](machine::StackSlotId id) {
                const auto at = frame_address(function, function.stack_slots[id.value]);
                if (at.mask_base) return native::DebugLocation{};
                return native::DebugLocation{native::DebugLocation::Kind::Memory,
                    dwarf_register(at.base), at.offset, false};
            };
            locations_.emplace(function, std::move(target));
        }
        std::vector<native::CfiState> block_cfi;
        if (cfi_ && (function.frame.prologue_block || !function.frame.components.empty())) {
            const auto framed = machine::framed_blocks(function);
            const auto states = machine::component_entry_states(function);
            std::vector<std::int32_t> slots;
            for (const auto& component : function.frame.components) {
                const auto slot = std::ranges::find_if(function.stack_slots,
                    [&](const machine::StackSlot& item) { return item.saved_register == component.saved; });
                slots.push_back(*slot->frame_offset);
            }
            block_cfi.resize(framed.size());
            for (const auto& block : function.blocks) {
                const auto id = block.id.value;
                auto& state = block_cfi[id];
                state = framed[id] && !function.frame.begins_at(block.id)
                    ? cfi_body_ : cfi_frame_.entry();
                for (const auto at : states[id]) {
                    state.saves.emplace_back(dwarf_register(function.frame.components[at].saved.id),
                                             slots[at] - state.stack_offset);
                }
            }
        }
        // The cold part (-freorder-blocks-and-partition) is a local function
        // of its own in .text.unlikely, with its own FDE.
        const auto cold_symbol = assembly_symbol(format_, function.symbol + ".cold");
        bool cold_part = false;
        const auto find = [&](machine::BlockId id) {
            return std::find_if(function.blocks.begin(), function.blocks.end(),
                                [&](const machine::Block& block) { return block.id == id; });
        };
        for (std::size_t index = 0; index < function.layout.size(); ++index) {
            const auto id = function.layout[index];
            const auto found = find(id);
            if (found == function.blocks.end()) continue;
            if (found->cold && !cold_part) {
                const auto cold_section = assembly_section_directive(
                    format_, {native::own_section(entity, options_) ? ".text.unlikely." + function.symbol
                                                  : std::string(".text.unlikely"),
                              AssemblySectionKind::Code, false, false, {}},
                    error, options_.group_sections.get());
                if (!cold_section) {
                    diagnostics_.error(function.location, error);
                    return false;
                }
                block_profile.end(out_);
                if (print_cfi) out_ << ".cfi_endproc\n";
                if (records_) records_->end(out_, symbol_name);
                if (debug_) debug_->split_function(out_, cold_symbol);
                out_ << ".size " << symbol_name << ", .-" << symbol_name << '\n' << *cold_section
                     << "\n.p2align 2\n.type " << cold_symbol << ",@function\n" << cold_symbol << ":\n";
                if (records_) records_->begin(out_, native::unwind_label_prefix(format_, entity) + ".cold", cfi_body_,
                                              options_.asynchronous_unwind_tables);
                if (print_cfi) {
                    out_ << ".cfi_startproc\n";
                    cfi_state_ = cfi_frame_.entry();
                }
                block_profile.begin(out_, profile_label + ".cold");
                cold_part = true;
            }
            block_profile.block(block_label(id), *found);
            out_ << block_label(id) << ":\n";
            for (const auto& label : function.labels) {
                if (label.block != id) continue;
                const auto& label_entity = hir_.labels.at(label.label.value);
                out_ << hir::local_label_symbol(hir_, label_entity) << ":\n";
                if (!label_entity.is_global) continue;
                const auto label_symbol = assembly_symbol(format_, label_entity.link_symbol);
                out_ << ".globl " << label_symbol << '\n'
                     << ".type " << label_symbol << ",@function\n"
                     << label_symbol << ":\n";
            }
            if (cfi_) {
                cfi_frame_.transition(out_, cfi_state_,
                    block_cfi.empty() ? cfi_body_ : block_cfi[id.value]);
            }
            native::CfiState island_return;
            for (std::size_t at = 0; at < found->instructions.size(); ++at) {
                const auto& instruction = found->instructions[at];
                emitting_block_ = id;
                emitting_index_ = at;
                if (!instruction.debug_continuation) {
                    if (locations_) {
                        debug_->variable_locations(out_, locations_->before(id, at),
                                                   &locations_->writing(id, at));
                    }
                    row(instruction);
                }
                emitted_ = &instruction;
                if (!block_cfi.empty() && instruction.opcode == Opcode::LocalLabel &&
                    instruction.operands.size() == 2) {
                    if (const auto* target = std::get_if<machine::BlockOperand>(&instruction.operands[1])) {
                        island_return = cfi_state_;
                        cfi_frame_.transition(out_, cfi_state_, block_cfi[target->target.value]);
                    } else {
                        cfi_frame_.transition(out_, cfi_state_, island_return);
                    }
                }
                if (debug_ && instruction.kind == machine::InstructionKind::Call &&
                    (instruction.opcode == Opcode::B || instruction.opcode == Opcode::Br))
                    debug_->call_site(out_, instruction.debug_call, true);
                if (instruction.frame_effect) emit_frame(instruction);
                else emit_target(instruction);
                if (debug_ && (instruction.opcode == Opcode::Bl || instruction.opcode == Opcode::Blr))
                    debug_->call_site(out_, instruction.debug_call, false,
                        locations_ ? locations_->writing(id, at) : native::DebugInfo::LocationState{});
            }
        }
        locations_.reset();
        if (print_cfi) out_ << ".cfi_endproc\n";
        if (records_) records_->end(out_, cold_part ? cold_symbol : symbol_name);
        if (debug_) {
            describe_homes(function);
            out_ << debug_->end_function(function.source, symbol_name, print_cfi) << ":\n";
        }
        block_profile.end(out_);
        const auto& part = cold_part ? cold_symbol : symbol_name;
        out_ << ".size " << part << ", .-" << part << '\n';
        block_profile.emit(out_);
        emit_jump_tables(function);
        emit_patch_cells(entity);
        return diagnostics_.errors() == 0;
    }

    // Writable, non-mergeable storage keeps equal initial values independently
    // patchable. References from both the code and the sink retain the cell.
    void emit_patch_cells(const hir::Function& entity) {
        if (patch_cells_.empty()) return;
        const auto section = ".data.cross.patch." + stem_;
        const auto group = entity.mergeable ? assembly_symbol(format_, entity.link_symbol) : std::string{};
        std::string error;
        const auto directive = assembly_section_directive(format_,
            {section, AssemblySectionKind::WritableData, false, entity.retain, group, true},
            error, options_.group_sections.get());
        if (!directive) {
            diagnostics_.error(entity.location, error);
            return;
        }
        out_ << *directive << '\n';
        for (const auto& [id, inst] : patch_cells_) {
            const auto bytes = inst->patch->field_bits / 8;
            const auto label = native::patch_cell_label(id);
            const auto& initial = inst->operands[1];
            out_ << ".p2align " << std::countr_zero(bytes) << '\n' << label << ":\n\t"
                 << (bytes == 8 ? ".xword " : bytes == 4 ? ".word " : bytes == 2 ? ".hword " : ".byte ")
                 << (std::holds_alternative<machine::SymbolOperand>(initial)
                         ? symbol(std::get<machine::SymbolOperand>(initial))
                         : hex(std::get<machine::ImmediateOperand>(initial).value))
                 << '\n' << label << ".end:\n";
        }
    }

    // The label of a literal of `bytes` (4, 8, or 16) with `words`, the
    // low and high 64 bits, in the function's literal pool.
    std::string literal(const machine::Operand& operand) {
        const auto& value = std::get<machine::LiteralPoolOperand>(operand).value;
        const auto bytes = value.mode.bits / 8U;
        const std::array words{value.value, value.high};
        const auto found = std::find_if(literals_.begin(), literals_.end(), [&](const Literal& entry) {
            return entry.words == words && entry.bytes == bytes;
        });
        const auto index = static_cast<std::size_t>(found - literals_.begin());
        if (found == literals_.end()) literals_.push_back({words, bytes});
        return ".Lcross.a64." + stem_ + ".literal." + std::to_string(index);
    }

    // The function's literal pool and jump tables follow it in its
    // read-only section: the literals widest first, each aligned to its
    // size. Relative entries use byte offsets from the table or, in a
    // compact table, instruction offsets from a label in the code.
    void emit_jump_tables(const machine::Function& function) {
        if (function.jump_tables.empty() && literals_.empty()) return;
        const auto& entity = hir_.function(function.source);
        native::LiteralPoolSections sections(out_, format_, options_, diagnostics_, function, entity,
                                             !entity.section && native::own_section(entity, options_));
        for (const unsigned bytes : {16U, 8U, 4U}) {
            for (std::size_t index = 0; index < literals_.size(); ++index) {
                const auto& entry = literals_[index];
                if (entry.bytes != bytes) continue;
                if (!sections.select(bytes, bytes)) return;
                out_ << ".p2align " << std::countr_zero(bytes) << "\n.Lcross.a64." << stem_ << ".literal." << index
                     << (bytes == 4 ? ":\n\t.word " : ":\n\t.xword ") << hex(entry.words[0]) << '\n';
                if (bytes == 16) out_ << "\t.xword " << hex(entry.words[1]) << '\n';
            }
        }
        if (!function.jump_tables.empty() && !sections.select()) return;
        for (std::size_t index = 0; index < function.jump_tables.size(); ++index) {
            const auto label = jump_table_label(hir_, function, index);
            const bool absolute = options_.code_model == CodeModel::Large;
            const auto& compact = compact_tables_[index];
            const bool scaled = compact.bytes != 0;
            const auto bytes = absolute ? 8U : scaled ? compact.bytes : 4U;
            if (bytes > 1) out_ << ".p2align " << std::countr_zero(bytes) << '\n';
            out_ << label << ":\n";
            const auto base = compact.anchor ? block_label(*compact.anchor) : label + ".base";
            for (const auto entry : function.jump_tables[index].entries) {
                if (absolute) out_ << "\t.xword " << block_label(entry) << '\n';
                else if (scaled)
                    out_ << (bytes == 1 ? "\t.byte (" : bytes == 2 ? "\t.hword (" : "\t.word (")
                         << block_label(entry) << '-' << base << ")/4\n";
                else out_ << "\t.word " << block_label(entry) << '-' << label << '\n';
            }
        }
    }

    // Frame slots that hold source objects for all of the body.
    void describe_homes(const machine::Function& function) {
        // A shrink-wrapped home needs CFI to follow its base across blocks.
        if (!debug_->variables() || !function.frame.program || (function.frame.prologue_block && !cfi_)) return;
        const bool fp = function.frame.dynamic_stack || function.frame.program->body_alignment > 16;
        if (cfi_) debug_->frame_base(dwarf_register(fp ? frame_pointer : stack_pointer),
            function.frame.program->stack_size - (fp ? function.frame.local_size : 0U));
        for (std::uint32_t index = 0; index < function.stack_slots.size(); ++index) {
            const auto& slot = function.stack_slots[index];
            // A shared local holds others outside its lifetime.
            if (slot.kind == machine::StackSlotKind::Local && !slot.elided && slot.frame_offset) {
                const auto at = frame_address(function, slot);
                if (!at.mask_base) debug_->slot_home(index, slot.name, dwarf_register(at.base), at.offset,
                                                     false, false, slot.frame_color.has_value());
            }
        }
    }

    const hir::Module& hir_;
    const Subtarget& subtarget_;
    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    native::DebugInfo* debug_;
    ObjectFormat format_;
    std::size_t emitted_instructions_{};
    native::FrameCfi cfi_frame_;
    native::CfiState cfi_state_;
    native::CfiState cfi_body_;
    std::optional<native::UnwindRecords> records_;
    bool cfi_{};
    // -g: where the variables of the function being emitted are, and the
    // instruction being emitted.
    std::optional<native::VariableLocations> locations_;
    machine::BlockId emitting_block_{};
    std::size_t emitting_index_{};
    const machine::Function* function_{};
    const Instruction* emitted_{};
    bool audit_writes_{resolved_bool(options_, "f.check-machine-writes")};
    native::DenseSet audit_reserved_;
    std::string stem_;
    std::ostringstream out_;
    std::unordered_map<std::uint64_t, std::size_t> vla_starts_;
    std::map<std::uint32_t, const Instruction*> patch_cells_;
    struct Literal {
        std::array<std::uint64_t, 2> words{};
        unsigned bytes{};
    };
    std::vector<Literal> literals_; // Indexed by the label's suffix.
    std::vector<CompactJumpTable> compact_tables_;
};

} // namespace

mir::ManagedAssembly emit_assembly(const machine::Module& module, const hir::Module& hir_module,
                                   const Subtarget& subtarget, const CompilerOptions& options,
                                   Diagnostics& diagnostics, native::DebugInfo* debug) {
    return Emitter(hir_module, subtarget, options, diagnostics, debug).run(module);
}

} // namespace cross::aarch64
