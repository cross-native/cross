// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/emission.hpp"

#include "backend/native/debug_info.hpp"
#include "backend/native/function_code.hpp"
#include "backend/native/frame_cfi.hpp"
#include "backend/native/variable_locations.hpp"
#include "target/aarch64/frame.hpp"
#include "target/aarch64/abi.hpp"
#include "target/aarch64/instructions.hpp"
#include "target/aarch64/jump_tables.hpp"
#include "target/aarch64/machine.hpp"
#include "target/assembly_format.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <sstream>
#include <string>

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

// The instructions that put `value` of `bits` (32 or 64) in `rd`: one
// movz, movn, or orr where one does, otherwise movz or movn and movk.
std::vector<std::string> materialize(const std::string& rd, std::uint64_t value, unsigned bits) {
    value &= low_mask(bits);
    const unsigned pieces = bits / 16U;
    unsigned zeros = 0;
    unsigned ones = 0;
    for (unsigned piece = 0; piece < pieces; ++piece) {
        const auto chunk = (value >> (16U * piece)) & 0xffffU;
        zeros += chunk == 0;
        ones += chunk == 0xffffU;
    }
    const auto zero = bits > 32 ? std::string("xzr") : std::string("wzr");
    const auto piece_text = [](std::uint64_t chunk, unsigned piece) {
        return "#" + hex(chunk) + (piece != 0 ? ", lsl #" + std::to_string(16U * piece) : "");
    };
    std::vector<std::string> result;
    if (zeros < pieces - 1U && ones < pieces - 1U && logical_immediate(value, bits)) {
        result.push_back("orr " + rd + ", " + zero + ", #" + hex(value));
        return result;
    }
    const bool inverted = ones > zeros;
    const auto skip = inverted ? 0xffffU : 0U;
    bool first = true;
    for (unsigned piece = 0; piece < pieces; ++piece) {
        const auto chunk = (value >> (16U * piece)) & 0xffffU;
        if (chunk == skip) continue;
        if (first) {
            result.push_back((inverted ? "movn " : "movz ") + rd + ", " +
                             piece_text(inverted ? (~chunk & 0xffffU) : chunk, piece));
            first = false;
        } else {
            result.push_back("movk " + rd + ", " + piece_text(chunk, piece));
        }
    }
    if (first) {
        result.push_back((inverted ? "movn " : "movz ") + rd + ", #0");
    }
    return result;
}

class Emitter {
public:
    Emitter(const hir::Module& hir_module, const Subtarget& subtarget,
            const CompilerOptions& options, Diagnostics& diagnostics, native::DebugInfo* debug)
        : hir_(hir_module), subtarget_(subtarget), options_(options), diagnostics_(diagnostics),
          debug_(debug && debug->active() ? debug : nullptr), format_(subtarget.object_format()),
          cfi_frame_(dwarf_register(stack_pointer), 0,
                     [](Register reg) { return dwarf_register(reg.id); },
                     [](unsigned reg) { return std::to_string(reg); }) {}

    mir::ManagedAssembly run(const machine::Module& module) {
        mir::ManagedAssembly result;
        for (const auto& function : module.functions) {
            out_.str({});
            out_.clear();
            if (!emit_function(function)) continue;
            result.functions.push_back(
                {function.source, out_.str(),
                 {function.frame.program ? function.frame.program->stack_size : 0U, function.frame.dynamic_stack}});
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
    // The bytes of the register a vector of `bits` occupies: 16b or 8b.
    static std::uint64_t byte_arrangement(unsigned bits) { return bits > 64 ? 1U : 0U; }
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
        if (operand.addend > 0) text += '+' + std::to_string(operand.addend);
        if (operand.addend < 0) text += std::to_string(operand.addend);
        return text;
    }

    std::string block_label(machine::BlockId block) const {
        return ".Lcross.a64." + stem_ + ".bb." + std::to_string(block.value);
    }

    std::int64_t frame_offset(const machine::StackSlotOperand& operand) const {
        const auto& slot = function_->stack_slots[operand.slot.value];
        return static_cast<std::int64_t>(slot.frame_offset.value_or(0)) + operand.offset -
            (function_->frame.dynamic_stack && slot.kind != machine::StackSlotKind::OutgoingArgument
                ? function_->frame.local_size : 0U);
    }

    std::string frame_base(const machine::StackSlotOperand& operand) const {
        return function_->frame.dynamic_stack &&
            function_->stack_slots[operand.slot.value].kind != machine::StackSlotKind::OutgoingArgument
                ? "x29" : "sp";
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
            "mov", "movz", "movn", "movk", "adr", "adrp", "add", "sub", "neg", "mul", "madd", "msub",
            "smull", "umull", "smaddl", "umaddl", "smsubl", "umsubl",
            "sdiv", "udiv", "and", "orr", "eor", "bic", "orn", "eon", "mvn", "lsl", "lsr", "asr",
            "lslv", "lsrv", "asrv", "ror", "rorv", "ubfx", "sbfx", "clz", "rbit", "rev", "rev16",
            "sxtb", "sxth", "sxtw", "uxtb", "uxth", "cset", "csetm", "csel", "csinc", "cinc", "csneg", "csinv", "ldr",
            "ldrb", "ldrsb", "ldrh", "ldrsh", "ldrsw", "ldur", "ldurb", "ldursb", "ldurh", "ldursh",
            "ldursw", "ldar", "ldarb", "ldarh", "ldxr", "ldxrb", "ldxrh", "ldaxr", "ldaxrb", "ldaxrh",
            "stxr", "stxrb", "stxrh", "stlxr", "stlxrb", "stlxrh"};
        constexpr std::string_view no_def[] = {"str", "strb", "strh", "stur", "sturb", "sturh", "stp", "ret", "b", "br", "brk", "nop", "stlr", "stlrb", "stlrh", "clrex", "dmb", "cbz", "cbnz", "tbz", "tbnz"};
        constexpr std::string_view vector_first_def[] = {
            "dup", "movi", "ins", "umov", "not", "cmeq", "cmgt", "cmge", "cmhi", "cmhs", "cmle", "cmlt",
            "sshl", "ushl", "shl", "sshr", "ushr", "addp", "umaxp", "addv", "faddp", "fcmeq", "fcmgt",
            "fcmge", "fcmle", "fcmlt", "uxtl", "sxtl", "xtn", "fcvtl", "fcvtn", "bsl", "bit", "bif",
            "fmla", "fmls", "ld1", "ld1r", "cmtst", "mla", "mls", "uminv", "umaxv", "sminv", "smaxv",
            "uminp", "sminp", "smaxp"};
        if (std::find(std::begin(vector_first_def), std::end(vector_first_def), mnemonic) !=
            std::end(vector_first_def)) {
            if (auto unit = reg_at(end + 1 + (text.substr(end + 1).starts_with('{') ? 1U : 0U))) {
                actual.insert(*unit);
            }
        } else if (mnemonic == "st1") {
        } else if (std::find(std::begin(first_def), std::end(first_def), mnemonic) != std::end(first_def) ||
                   mnemonic == "ldp" || mnemonic == "ldpsw") {
            if (auto unit = reg_at(end + 1)) actual.insert(*unit);
            if (mnemonic.starts_with("ldp")) if (auto unit = reg_at(text.find(',') + 1)) actual.insert(*unit);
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

    void line(const std::string& text) {
        ++emitted_instructions_;
        if (audit_writes_) check_writes(text);
        out_ << '\t' << text << '\n';
    }

    // `add rd, base, #offset` for offsets up to 24 bits.
    void add_offset(const std::string& rd, const std::string& base, std::int64_t offset) {
        const auto magnitude = static_cast<std::uint64_t>(offset < 0 ? -offset : offset);
        const auto* mnemonic = offset < 0 ? "sub " : "add ";
        if (magnitude > 0xffffffU) {
            diagnostics_.error(function_->location,
                               "internal error: AArch64 frame offset exceeds 24 bits");
            return;
        }
        if (magnitude == 0) {
            if (rd != base) line("mov " + rd + ", " + base);
            return;
        }
        auto from = base;
        if (const auto high = magnitude & 0xfff000U; high != 0) {
            line(mnemonic + rd + ", " + from + ", #" + std::to_string(high));
            from = rd;
        }
        if (const auto low = magnitude & 0xfffU; low != 0) {
            line(mnemonic + rd + ", " + from + ", #" + std::to_string(low));
        }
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
        if (const auto* stack = std::get_if<machine::StackSlotOperand>(&address)) {
            const auto offset = frame_offset(*stack);
            if (immediate(frame_base(*stack), offset)) return;
            // A far slot: its address in the frame scratch register, which
            // the instruction clobbers.
            const auto scratch = gpr(frame_scratch, 64);
            if (std::find(instruction.clobbers.begin(), instruction.clobbers.end(), scratch) ==
                instruction.clobbers.end()) {
                diagnostics_.error(instruction.location,
                                   "internal error: AArch64 far frame access has no scratch");
                return;
            }
            const auto base = register_name(frame_scratch, 64);
            const auto low = offset & 0xfff;
            add_offset(base, frame_base(*stack), offset - low);
            if (!immediate(base, low)) {
                add_offset(base, base, low);
                (void)immediate(base, 0);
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
        if (const auto* stack = std::get_if<machine::StackSlotOperand>(&address)) {
            const auto offset = frame_offset(*stack);
            text = "[" + frame_base(*stack) + (offset != 0 ? ", #" + std::to_string(offset) : std::string{}) + "]";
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
            static constexpr std::string_view shifts[] = {"lsl", "lsr", "asr"};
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
        // The copy of a vector into the result that an operation which
        // keeps the rest of its result needs where they differ.
        const auto copy_into_result = [&](std::size_t source) {
            const auto& from = register_at(instruction, source);
            const auto& to = instruction.defs.front();
            if (physical(from) == physical(to)) return;
            const auto bytes = byte_arrangement(to.mode.bits);
            line("mov " + vector(to, bytes) + ", " + vector(from, bytes));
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
        case Opcode::MovImmediate:
            for (const auto& text :
                 materialize(def(width), immediate_at(instruction, 0), width)) {
                line(text);
            }
            return;
        case Opcode::StackAddress:
            add_offset(def(64), frame_base(std::get<machine::StackSlotOperand>(instruction.operands[0])),
                       frame_offset(std::get<machine::StackSlotOperand>(instruction.operands[0])));
            return;
        case Opcode::ReadStackPointer:
        case Opcode::StackSave:
            line("mov " + def(64) + ", sp");
            return;
        case Opcode::StackRestore:
            line("mov sp, " + operand(0, 64));
            return;
        case Opcode::StackAllocate: {
            const auto trap = ".Lcross.a64." + stem_ + ".vla.trap." + std::to_string(emitted_instructions_);
            const auto done = trap + ".done";
            const auto bound = register_at(instruction, 0);
            const bool sign = immediate_at(instruction, 3) != 0;
            if (bound.mode.bits <= 32) line(std::string(sign ? "sxtw x16, " : "mov w16, ") + narrow(bound));
            else line("mov x16, " + wide(bound));
            line("cmp x16, #0");
            line(std::string(sign ? "b.le " : "b.eq ") + trap);
            for (const auto& text : materialize("x17", immediate_at(instruction, 1), 64)) line(text);
            line("umulh " + def(64) + ", x16, x17");
            line("cbnz " + def(64) + ", " + trap);
            line("mul x16, x16, x17");
            line("mov x17, sp");
            line("cmp x17, x16");
            line("b.lo " + trap);
            line("sub x16, x17, x16");
            const auto alignment = std::max<std::uint64_t>(16, immediate_at(instruction, 2));
            line("and x16, x16, #" + hex(~(alignment - 1U)));
            const auto outgoing = function_->frame.outgoing_argument_size;
            if (outgoing != 0) {
                for (const auto& text : materialize("x17", (outgoing + 15U) & ~15U, 64)) line(text);
                line("cmp x16, x17");
                line("b.lo " + trap);
                line("sub x17, x16, x17");
                line("mov sp, x17");
            } else line("mov sp, x16");
            line("mov " + def(64) + ", x16");
            line("b " + done);
            out_ << trap << ":\n";
            line("brk #0");
            out_ << done << ":\n";
            return;
        }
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
        case Opcode::Adr:
            line("adr " + def(64) + ", " +
                 block_label(std::get<machine::BlockOperand>(instruction.operands[0]).target));
            return;
        case Opcode::Add: three("add"); return;
        case Opcode::Sub: three("sub"); return;
        case Opcode::Mul: three("mul"); return;
        case Opcode::Smulh: three("smulh"); return;
        case Opcode::Umulh: three("umulh"); return;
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
        case Opcode::Rev16: two("rev16", 32, 32); return;
        case Opcode::Ubfx:
        case Opcode::Sbfx:
            line(std::string(opcode == Opcode::Ubfx ? "ubfx " : "sbfx ") + def(width) + ", " +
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
        case Opcode::AddExtended: {
            const auto shift = immediate_at(instruction, 2);
            line("add " + def(64) + ", " + operand(0, 64) + ", " + operand(1, 32) +
                 (immediate_at(instruction, 3) == 2 ? ", sxtw" : ", uxtw") +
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
            line(std::string(opcode == Opcode::Cmp ? "cmp " : opcode == Opcode::Cmn ? "cmn " : "tst ") +
                 operand(0, bits) + ", " + operand(1, bits));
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
        case Opcode::ClearExclusive: line("clrex"); return;
        case Opcode::AtomicFence:
            if (immediate_at(instruction, 0)) line(immediate_at(instruction, 0) == 1 ? "dmb ishld" : "dmb ish");
            return;
        case Opcode::Brk: line("brk #" + std::to_string(immediate_at(instruction, 0))); return;
        case Opcode::Nop: line("nop"); return;
        case Opcode::FmovImmediate: {
            const auto value = immediate_at(instruction, 0);
            line("fmov " + def(width) + ", " +
                 (value == 0 ? register_name(zero_register, width)
                             : "#" + floating_text(value, width)));
            return;
        }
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
            line(mnemonic + def(width) + ", " + operand(0, from));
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
            copy_into_result(0);
            line("ins " + lane(instruction.defs.front(), bits, immediate_at(instruction, 2)) + ", " +
                 operand(1, bits > 32 ? 64 : 32));
            return;
        }
        case Opcode::VectorInsertLane: {
            const auto bits = immediate_at(instruction, 4);
            copy_into_result(0);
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
        case Opcode::VectorSxtl: resize("sxtl", -3); return;
        case Opcode::VectorXtn: resize("xtn", 3); return;
        case Opcode::VectorFcvtl: resize("fcvtl", -3); return;
        case Opcode::VectorFcvtn: resize("fcvtn", 3); return;
        case Opcode::VectorSelect: {
            const auto bytes = immediate_at(instruction, 3);
            const auto& to = instruction.defs.front();
            const auto& mask = register_at(instruction, 0);
            const auto& truth = register_at(instruction, 1);
            const auto& falsity = register_at(instruction, 2);
            const auto text = [&](const Register& value) { return vector(value, bytes); };
            if (physical(to) == physical(mask)) {
                line("bsl " + text(to) + ", " + text(truth) + ", " + text(falsity));
            } else if (physical(to) == physical(falsity)) {
                line("bit " + text(to) + ", " + text(truth) + ", " + text(mask));
            } else if (physical(to) == physical(truth)) {
                line("bif " + text(to) + ", " + text(falsity) + ", " + text(mask));
            } else {
                line("mov " + text(to) + ", " + text(mask));
                line("bsl " + text(to) + ", " + text(truth) + ", " + text(falsity));
            }
            return;
        }
        case Opcode::VectorCmtst: lanes("cmtst", 2); return;
        case Opcode::VectorFmla:
        case Opcode::VectorFmls:
        case Opcode::VectorMla:
        case Opcode::VectorMls: {
            const auto arrangement = immediate_at(instruction, 3);
            copy_into_result(0);
            line(std::string(opcode == Opcode::VectorFmla   ? "fmla "
                             : opcode == Opcode::VectorFmls ? "fmls "
                             : opcode == Opcode::VectorMla  ? "mla "
                                                            : "mls ") +
                 vector(instruction.defs.front(), arrangement) + ", " +
                 vector(register_at(instruction, 1), arrangement) + ", " +
                 vector(register_at(instruction, 2), arrangement));
            return;
        }
        case Opcode::VectorFmulElement:
        case Opcode::VectorFmlaElement:
        case Opcode::VectorFmlsElement: {
            const bool accumulates = opcode != Opcode::VectorFmulElement;
            const auto first = accumulates ? 1U : 0U;
            const auto arrangement = immediate_at(instruction, first + 3);
            if (accumulates) copy_into_result(0);
            line(std::string(opcode == Opcode::VectorFmulElement   ? "fmul "
                             : opcode == Opcode::VectorFmlaElement ? "fmla "
                                                                   : "fmls ") +
                 vector(instruction.defs.front(), arrangement) + ", " +
                 vector(register_at(instruction, first), arrangement) + ", " +
                 lane(register_at(instruction, first + 1), element_bits(arrangement),
                      immediate_at(instruction, first + 2)));
            return;
        }
        case Opcode::VectorSt1Lane:
            line("st1 {v" + std::to_string(physical(register_at(instruction, 0)) - first_vector) + "." +
                 element_letter(immediate_at(instruction, 2)) + "}[" + std::to_string(immediate_at(instruction, 3)) +
                 "], [" + operand(1, 64) + "]");
            return;
        case Opcode::VectorLd1r:
            line("ld1r {" + vector(instruction.defs.front(), immediate_at(instruction, 1)) + "}, [" +
                 operand(0, 64) + "]");
            return;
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
        case Opcode::VectorConstant: {
            const auto bytes = immediate_at(instruction, 2) != 0 ? 16U : 8U;
            const auto label = literal({immediate_at(instruction, 0), immediate_at(instruction, 1)}, bytes);
            const auto page = name(instruction.defs[1], 64);
            line("adrp " + page + ", " + label);
            line("ldr " + name(instruction.defs[0], bytes * 8U) + ", [" + page + ", :lo12:" + label + "]");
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
        switch (effect.operation) {
        case machine::FrameOperation::AdjustStack:
            add_offset("sp", "sp", effect.stack_delta);
            break;
        case machine::FrameOperation::CopyBase:
            line("mov " + reg(*effect.destination) + ", " + reg(effect.base));
            break;
        case machine::FrameOperation::Save:
        case machine::FrameOperation::Restore: {
            const bool save = effect.operation == machine::FrameOperation::Save;
            const auto& transfers = effect.transfers;
            const bool pair = transfers.size() == 2;
            const auto registers = pair ? reg(transfers[0].reg) + ", " + reg(transfers[1].reg)
                                        : reg(transfers[0].reg);
            const auto* mnemonic = pair ? (save ? "stp " : "ldp ") : (save ? "str " : "ldr ");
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
        }
        if (cfi_) {
            cfi_frame_.transition(out_, cfi_state_, cfi_frame_.after(cfi_state_, effect));
        }
        emitted_ = parent;
    }

    void emit_epilogue() {
        if (!function_->frame.program) return;
        // The epilogue keeps what is in registers it does not restore.
        if (locations_) {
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
        for (const auto& instruction : function_->frame.program->epilogue) emit_frame(instruction);
    }

    // --- Control ---

    void emit_branch_to(machine::BlockId target, std::optional<machine::BlockId> next) {
        if (next && *next == target) return;
        line("b " + block_label(target));
    }

    void emit_control(const Instruction& instruction, std::optional<machine::BlockId> next) {
        emitted_ = &instruction;
        switch (instruction.kind) {
        case machine::InstructionKind::Copy: {
            if (instruction.defs.empty() || instruction.uses.empty()) {
                const bool load = !instruction.defs.empty();
                const auto value = load ? instruction.defs.front() : instruction.uses.front();
                const auto bytes = value.mode.bits <= 8    ? 1U
                                   : value.mode.bits <= 16 ? 2U
                                   : value.mode.bits <= 32 ? 4U
                                   : value.mode.bits <= 64 ? 8U
                                                           : 16U;
                // A SIMD and floating-point register moves the view of the
                // access's width.
                if (vector_register(physical(value))) {
                    memory(instruction, load ? "ldr" : "str", load ? "ldur" : "stur",
                           register_name(physical(value), bytes * 8U), 0, bytes);
                    return;
                }
                const auto data = register_name(physical(value), bytes > 4 ? 64 : 32);
                memory(instruction, load ? (bytes == 1 ? "ldrb" : bytes == 2 ? "ldrh" : "ldr")
                                         : (bytes == 1 ? "strb" : bytes == 2 ? "strh" : "str"),
                       load ? (bytes == 1 ? "ldurb" : bytes == 2 ? "ldurh" : "ldur")
                            : (bytes == 1 ? "sturb" : bytes == 2 ? "sturh" : "stur"), data, 0, bytes);
                return;
            }
            const auto to = physical(instruction.defs.front());
            const auto from = physical(instruction.uses.front());
            if (to != from && instruction.defs.front().mode.bits > 64) {
                // A whole vector register.
                line("mov " + vector(instruction.defs.front(), 1) + ", " + vector(instruction.uses.front(), 1));
            } else if (to != from) {
                const auto bits = instruction.defs.front().mode.bits > 32 ? 64U : 32U;
                line((vector_register(to) || vector_register(from) ? "fmov " : "mov ") +
                     register_name(to, bits) + ", " + register_name(from, bits));
            }
            return;
        }
        case machine::InstructionKind::Call: {
            const auto& callee = instruction.operands.front();
            const auto* direct = std::get_if<machine::SymbolOperand>(&callee);
            if (instruction.must_tail) {
                emit_epilogue();
                if (direct) line("b " + symbol(*direct));
                else line("br " + wide(std::get<machine::RegisterOperand>(callee).value));
                tail_transfer_ = true;
                return;
            }
            if (direct) line("bl " + symbol(*direct));
            else line("blr " + wide(std::get<machine::RegisterOperand>(callee).value));
            return;
        }
        case machine::InstructionKind::Branch:
            emit_branch_to(std::get<machine::BlockOperand>(instruction.operands.front()).target,
                           next);
            return;
        case machine::InstructionKind::ConditionalBranch: {
            if (instruction.condition_predicate == Opcode::BranchZero || instruction.condition_predicate == Opcode::BranchBit) {
                const bool bit = instruction.condition_predicate == Opcode::BranchBit;
                const auto truth = std::get<machine::BlockOperand>(instruction.operands[bit ? 3 : 2]).target;
                const auto falsity = std::get<machine::BlockOperand>(instruction.operands[bit ? 4 : 3]).target;
                const bool inverted = next && *next == truth;
                const bool nonzero = (immediate_at(instruction, bit ? 2 : 1) != 0) != inverted;
                line(std::string(bit ? (nonzero ? "tbnz " : "tbz ") : (nonzero ? "cbnz " : "cbz ")) +
                     name(register_at(instruction, 0)) +
                     (bit ? ", #" + std::to_string(immediate_at(instruction, 1)) : "") + ", " +
                     block_label(inverted ? falsity : truth));
                if (!inverted) emit_branch_to(falsity, next);
                return;
            }
            const auto condition = static_cast<Condition>(immediate_at(instruction, 0));
            const auto truth = std::get<machine::BlockOperand>(instruction.operands[1]).target;
            const auto falsity = std::get<machine::BlockOperand>(instruction.operands[2]).target;
            if (next && *next == truth) {
                line(std::string(branch_mnemonic(invert(condition))) + ' ' +
                     block_label(falsity));
                return;
            }
            line(std::string(branch_mnemonic(condition)) + ' ' + block_label(truth));
            emit_branch_to(falsity, next);
            return;
        }
        case machine::InstructionKind::IndirectBranch:
            line("br " + wide(register_at(instruction, 0)));
            return;
        case machine::InstructionKind::Return:
            if (tail_transfer_) return;
            emit_epilogue();
            line("ret");
            return;
        case machine::InstructionKind::Unreachable: return;
        case machine::InstructionKind::Trap: line("brk #1000"); return;
        case machine::InstructionKind::Scratch:
            diagnostics_.error(instruction.location, "unmaterialized allocation scratch");
            return;
        case machine::InstructionKind::Target: emit_target(instruction); return;
        }
    }

    // --- Functions ---

    bool own_section(const hir::Function& entity) const {
        return options_.function_sections || entity.retain || entity.mergeable ||
               entity.temperature != hir::FunctionTemperature::Normal;
    }

    bool emit_function(const machine::Function& function) {
        emitted_instructions_ = 0;
        function_ = &function;
        literals_.clear();
        const auto& entity = hir_.function(function.source);
        emitted_ = nullptr;
        if (audit_writes_) audit_reserved_ = allocation_register_file(subtarget_, options_, *abi_model(entity.abi)).reserved;
        stem_ = hir::label_stem(entity);
        const auto symbol_name = assembly_symbol(format_, function.symbol);
        const auto section =
            entity.section ? *entity.section
            : own_section(entity)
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
        cfi_ = (options_.unwind_tables || options_.asynchronous_unwind_tables ||
                (debug_ && debug_->frames())) &&
               assembly_uses_dwarf_cfi(format_);
        cfi_state_ = cfi_frame_.entry();
        cfi_body_ = cfi_state_;
        if (function.frame.program) {
            for (const auto& instruction : function.frame.program->prologue) {
                cfi_body_ = cfi_frame_.after(cfi_body_, *instruction.frame_effect);
            }
        }
        if (debug_) debug_->begin_function(function.source);
        if (cfi_) out_ << ".cfi_startproc\n";
        if (function.frame.program) {
            for (const auto& instruction : function.frame.program->prologue) {
                if (debug_) debug_->row(out_, function.location);
                emit_frame(instruction);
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
            locations_.emplace(function, std::move(target));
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
                    format_, {own_section(entity) ? ".text.unlikely." + function.symbol
                                                  : std::string(".text.unlikely"),
                              AssemblySectionKind::Code, false, false, {}},
                    error, options_.group_sections.get());
                if (!cold_section) {
                    diagnostics_.error(function.location, error);
                    return false;
                }
                if (cfi_) out_ << ".cfi_endproc\n";
                if (debug_) debug_->split_function(out_, cold_symbol);
                out_ << ".size " << symbol_name << ", .-" << symbol_name << '\n' << *cold_section
                     << "\n.p2align 2\n.type " << cold_symbol << ",@function\n" << cold_symbol << ":\n";
                if (cfi_) {
                    out_ << ".cfi_startproc\n";
                    cfi_state_ = cfi_frame_.entry();
                }
                cold_part = true;
            }
            const auto next = index + 1 < function.layout.size() &&
                                      find(function.layout[index + 1])->cold == found->cold
                                  ? std::optional<machine::BlockId>(function.layout[index + 1])
                                  : std::nullopt;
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
            if (cfi_) cfi_frame_.transition(out_, cfi_state_, cfi_body_);
            tail_transfer_ = false;
            for (std::size_t at = 0; at < found->instructions.size(); ++at) {
                const auto& instruction = found->instructions[at];
                emitting_block_ = id;
                emitting_index_ = at;
                if (locations_) {
                    debug_->variable_locations(out_, locations_->before(id, at),
                                               &locations_->writing(id, at));
                }
                row(instruction);
                emit_control(instruction, next);
            }
        }
        locations_.reset();
        native::finish_function_code(emitted_instructions_ != 0, [&](const auto& trap) {
            emit_control(trap, std::nullopt);
        });
        if (cfi_) out_ << ".cfi_endproc\n";
        if (debug_) {
            describe_homes(function);
            out_ << debug_->end_function(function.source, symbol_name, cfi_) << ":\n";
        }
        const auto& part = cold_part ? cold_symbol : symbol_name;
        out_ << ".size " << part << ", .-" << part << '\n';
        emit_jump_tables(function);
        return diagnostics_.errors() == 0;
    }

    // The label of a vector literal of `bytes` (8 or 16) with `words`, the
    // low and high 64 bits, in the function's literal pool.
    std::string literal(std::array<std::uint64_t, 2> words, unsigned bytes) {
        if (bytes == 8) words[1] = 0;
        const auto found = std::find_if(literals_.begin(), literals_.end(), [&](const Literal& entry) {
            return entry.words == words && entry.bytes == bytes;
        });
        const auto index = static_cast<std::size_t>(found - literals_.begin());
        if (found == literals_.end()) literals_.push_back({words, bytes});
        return ".Lcross.a64." + stem_ + ".literal." + std::to_string(index);
    }

    // The function's literal pool and jump tables follow it in its
    // read-only section: the literals widest first, each aligned to its
    // size. A jump table entry is its block's offset from the table, which
    // needs no absolute relocation.
    void emit_jump_tables(const machine::Function& function) {
        if (function.jump_tables.empty() && literals_.empty()) return;
        const auto& entity = hir_.function(function.source);
        std::string error;
        const auto directive = function_data_section_directive(
            format_, function.symbol, !entity.section && own_section(entity),
            entity.mergeable ? assembly_symbol(format_, function.symbol) : std::string{}, error,
            options_.group_sections.get());
        if (!directive) {
            diagnostics_.error(function.location, error);
            return;
        }
        out_ << *directive << '\n';
        for (const unsigned bytes : {16U, 8U}) {
            for (std::size_t index = 0; index < literals_.size(); ++index) {
                const auto& entry = literals_[index];
                if (entry.bytes != bytes) continue;
                out_ << ".p2align " << (bytes == 16 ? 4 : 3) << "\n.Lcross.a64." << stem_ << ".literal." << index
                     << ":\n\t.xword " << hex(entry.words[0]) << '\n';
                if (bytes == 16) out_ << "\t.xword " << hex(entry.words[1]) << '\n';
            }
        }
        for (std::size_t index = 0; index < function.jump_tables.size(); ++index) {
            const auto label = jump_table_label(hir_, function, index);
            out_ << ".p2align 2\n" << label << ":\n";
            for (const auto entry : function.jump_tables[index].entries) {
                out_ << "\t.word " << block_label(entry) << '-' << label << '\n';
            }
        }
    }

    // Frame slots that hold source objects for all of the body.
    void describe_homes(const machine::Function& function) {
        if (!debug_->variables() || !function.frame.program) return;
        const auto base = dwarf_register(function.frame.dynamic_stack ? frame_pointer : stack_pointer);
        const auto offset = function.frame.dynamic_stack ? function.frame.local_size : 0U;
        if (cfi_) debug_->frame_base(base, function.frame.program->stack_size - offset);
        for (std::uint32_t index = 0; index < function.stack_slots.size(); ++index) {
            const auto& slot = function.stack_slots[index];
            // A shared local holds others outside its lifetime.
            if (slot.kind == machine::StackSlotKind::Local && !slot.elided && slot.frame_offset &&
                !slot.frame_color) {
                debug_->slot_home(index, slot.name, base, *slot.frame_offset - static_cast<std::int64_t>(offset));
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
    // A [[musttail]] transfer left the function; the return after it emits
    // nothing.
    bool tail_transfer_{};
    // The function's vector literals, by their index in its pool.
    struct Literal {
        std::array<std::uint64_t, 2> words{};
        unsigned bytes{};
    };
    std::vector<Literal> literals_;
};

} // namespace

mir::ManagedAssembly emit_assembly(const machine::Module& module, const hir::Module& hir_module,
                                   const Subtarget& subtarget, const CompilerOptions& options,
                                   Diagnostics& diagnostics, native::DebugInfo* debug) {
    return Emitter(hir_module, subtarget, options, diagnostics, debug).run(module);
}

} // namespace cross::aarch64
