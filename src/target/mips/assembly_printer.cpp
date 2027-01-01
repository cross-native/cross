// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/function_plan.hpp"

#include "backend/native/jump_tables.hpp"
#include "backend/native/literal_pool.hpp"

#include <cctype>
#include <iomanip>
#include <iostream>

namespace cross::mips::detail {

static std::string quoted(std::string_view text) {
    return '"' + std::string(text) + '"';
}

std::string assembly_symbol(std::string_view symbol) {
    const bool simple = !symbol.empty() &&
        std::all_of(symbol.begin(), symbol.end(), [](unsigned char ch) {
            return (ch >= 'a' && ch <= 'z') ||
                   (ch >= 'A' && ch <= 'Z') ||
                   (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' ||
                   ch == '$';
        });
    return simple ? std::string(symbol) : quoted(symbol);
}

// The operand of a %hi or %lo relocation.
std::string symbol_expression(const machine::SymbolOperand& symbol) {
    auto result = assembly_symbol(symbol.name);
    if (symbol.addend > 0) result += '+';
    if (symbol.addend != 0) result += std::to_string(symbol.addend);
    return result;
}

bool safe_assembly_text(std::string_view text) {
    return !text.empty() &&
           std::all_of(text.begin(), text.end(), [](unsigned char ch) {
               return ch >= 0x20 && ch != 0x7f && ch != '"' && ch != '\\';
           });
}

const VectorLiteral& FunctionPlanner::vector_literal(
    const machine::Function& function, const machine::ImmediateOperand& immediate) {
    const auto local = std::ranges::find(plan_.vector_literals, immediate, &VectorLiteral::value);
    if (local != plan_.vector_literals.end()) return *local;
    if (plan_.shared_literals) {
        plan_.used_shared_literals = true;
        const auto& entries = plan_.shared_literals->vectors;
        const auto shared = std::ranges::find(entries, immediate, &VectorLiteral::value);
        if (shared != entries.end()) return *shared;
    }
    const auto index = plan_.vector_literals.size();
    plan_.vector_literals.push_back({immediate, label_prefix(function) + ".vector." + std::to_string(index)});
    return plan_.vector_literals.back();
}

// The function's literals follow it. In the shared read-only section,
// or the first section of a data base that admits them, later functions
// of its unit use them too.
void FunctionPlanner::emit_literal_pools(const machine::Function& function, std::ostream& out) {
    if (plan_.float_literals.empty() && plan_.integer_literals.empty() && plan_.vector_literals.empty()) return;
    const auto& entity = hir_.function(function.source);
    native::LiteralPoolSections sections(out, format_, options_, diagnostics_, function, entity,
                                         !entity.section && native::own_section(entity, options_));
    const auto* base = literal_data_base(options_);
    for (const auto& literal : plan_.float_literals) {
        const auto size = literal.width / 8U;
        if (!sections.select(size, size, base)) return;
        out << ".p2align " << (literal.width == 32 ? 2 : 3) << '\n'
                << literal.label << ":\n\t"
                << (literal.width == 32 ? ".word " : ".quad ")
                << literal.bits << '\n';
    }
    for (const auto& literal : plan_.integer_literals) {
        if (!sections.select(8, 8, base)) return;
        out << ".p2align 3\n"
                << literal.label << ":\n\t.quad "
                << literal.bits << '\n';
    }
    for (const auto& literal : plan_.vector_literals) {
        if (!sections.select(16, 16, nullptr)) return;
        out << ".p2align 4\n" << literal.label << ":\n\t.quad " << literal.value.value
            << ", " << literal.value.high << '\n';
    }
    if (plan_.shared_literals) {
        auto& vectors = plan_.shared_literals->vectors;
        vectors.insert(vectors.end(), plan_.vector_literals.begin(), plan_.vector_literals.end());
        plan_.shared_literals->floats.insert(plan_.shared_literals->floats.end(),
                                        plan_.float_literals.begin(),
                                        plan_.float_literals.end());
        plan_.shared_literals->integers.insert(plan_.shared_literals->integers.end(),
                                          plan_.integer_literals.begin(),
                                          plan_.integer_literals.end());
    }
    plan_.float_literals.clear();
    plan_.integer_literals.clear();
    plan_.vector_literals.clear();
}

// The function's jump tables follow it in its read-only section: an
// entry is the address of its block, a doubleword only under the large
// code model, or under PIC that address's distance from _gp.
void FunctionPlanner::emit_jump_tables(const machine::Function& function, std::ostream& out) {
    const auto& entity = hir_.function(function.source);
    const bool split = !entity.section && native::own_section(entity, options_);
    const auto group = entity.mergeable ? assembly_symbol(function.symbol) : std::string{};
    const bool gp_relative = pic_ == PicModel::Pic;
    const bool wide = large_code_model() && !gp_relative;
    std::string section;
    for (std::size_t index = 0; index < function.jump_tables.size(); ++index) {
        std::string error;
        std::optional<std::string> directive;
        if (const auto* base = jump_table_base(function, index)) {
            directive = assembly_section_directive(
                format_,
                {base->sections.front() + (split ? "." + function.symbol : std::string{}),
                 base->writable ? AssemblySectionKind::WritableData
                                : AssemblySectionKind::ReadOnlyData,
                 false, false, group},
                error, options_.section_group);
        } else {
            directive = function_data_section_directive(
                format_, function.symbol, split, group, error,
                options_.section_group);
        }
        if (!directive) {
            diagnostics_.error(function.location, error);
            return;
        }
        if (*directive != section) out << *directive << '\n';
        section = *directive;
        out << ".p2align " << (wide ? 3 : 2) << '\n'
                << jump_table_label(hir_, function, index) << ":\n";
        for (const auto entry : function.jump_tables[index].entries) {
            out << (gp_relative ? "\t.gpword " : wide ? "\t.dword " : "\t.word ")
                    << block_label(function, entry) << '\n';
        }
    }
}

// The data base that holds a jump table of the function, if any.
const DataBaseOptions* FunctionPlanner::jump_table_base(const machine::Function& function,
                                       std::size_t index) const {
    if (pic_ == PicModel::Pic || large_code_model() || index >= function.jump_tables.size()) {
        return nullptr;
    }
    return jump_table_data_base(options_, function.jump_tables[index].entries.size() * 4U);
}

static bool identifier_character(unsigned char ch) {
    return std::isalnum(ch) || ch == '_' || ch == '.' || ch == '$';
}

// These opcodes take a symbol or label, never a register.  Cross symbols
// may legally contain '$', so they are exempt from register respelling.
static bool symbolic_operand_only(std::string_view opcode) {
    return opcode == "j" || opcode == "jal" || opcode == "b" ||
           opcode == "bc" || opcode == "balc";
}

// Rewrite `$name` GPR operands to `$number`.  Applied once, at the single
// point where operand text reaches the output stream, so literal operand
// strings elsewhere in the emitter stay readable.  Idempotent: a numeric
// spelling is not a GPR name and passes through untouched.
std::string respell_registers(std::string_view operands, bool numeric_gprs) {
    if (!numeric_gprs ||
        operands.find('$') == std::string_view::npos) {
        return std::string(operands);
    }
    std::string result;
    result.reserve(operands.size());
    for (std::size_t index = 0; index < operands.size(); ++index) {
        const auto ch = operands[index];
        if (ch != '$' ||
            (index != 0 &&
             identifier_character(
                 static_cast<unsigned char>(operands[index - 1])))) {
            result.push_back(ch);
            continue;
        }
        auto end = index + 1;
        while (end < operands.size() &&
               std::isalnum(static_cast<unsigned char>(operands[end]))) {
            ++end;
        }
        const auto id = gpr_id(operands.substr(index + 1,
                                               end - index - 1));
        if (!id ||
            (end < operands.size() &&
             identifier_character(
                 static_cast<unsigned char>(operands[end])))) {
            result.push_back(ch);
            continue;
        }
        result += '$';
        result += std::to_string(id->value);
        index = end - 1;
    }
    return result;
}

static void print_word(std::ostream& out, const IssuedInstruction& word, bool numeric_gprs) {
    const auto opcode = std::string_view(word.mnemonic);
    const auto operands = std::string_view(word.operands);
    if (word.encoding) {
        out << "\t.word\t0x" << std::hex << std::setw(8)
            << std::setfill('0') << *word.encoding << std::dec << std::setfill(' ');
        if (!opcode.empty()) out << "\t# " << opcode;
        if (!operands.empty()) {
            out << (opcode.empty() ? "\t# " : " ") << respell_registers(operands, numeric_gprs);
        }
        out << '\n';
        return;
    }
    if (!word.jalr_hint.empty())
        out << "\t.reloc\t.,R_MIPS_JALR," << word.jalr_hint << '\n';
    // GNU as accepts a symbol through LAPC, the ADDIUPC assembly alias.
    out << '\t' << (opcode == "addiupc" && !word.targets.empty() ? "lapc" : opcode);
    if (!operands.empty()) {
        out << '\t';
        if (numeric_gprs && !symbolic_operand_only(opcode))
            out << respell_registers(operands, numeric_gprs);
        else
            out << operands;
    }
    out << '\n';
}

void print_function_code(std::ostream& output, std::string_view directives,
                         std::span<const PlannedCode> code, bool numeric_gprs,
                         const machine::Function& function, native::EndingRecorder& endings,
                         std::span<std::size_t> positions) {
    bool delay = false, returning = false;
    std::optional<machine::BlockId> block;
    std::size_t printed = 0;
    for (const auto& record : code) {
        const auto* word = std::get_if<IssuedInstruction>(&record);
        const auto* label = std::get_if<PlannedLabel>(&record);
        const auto mark = [&] {
            if (!positions.empty()) positions[static_cast<std::size_t>(&record - code.data())] = static_cast<std::size_t>(output.tellp());
        };
        if (!word && !label) {
            mark();
            endings.barrier();
            continue;
        }
        const auto offset = static_cast<std::size_t>(word ? word->directive_offset : label->directive_offset);
        output << directives.substr(printed, offset - printed);
        if (word) {
            const auto at = endings.active() ? output.tellp() : std::streampos{};
            print_word(output, *word, numeric_gprs);
            if (endings.active()) {
                if (block != word->block && word->block.value < function.blocks.size() && !delay) {
                    endings.block(function.blocks[word->block.value]);
                    block = word->block;
                }
                const bool ret = word->opcode == InstructionCostId{Instruction::Jr} &&
                    word->effects.reads.test(31) && word->flow == WordFlow::Jump;
                const bool compact_return = word->flow == WordFlow::Exit && word->mnemonic == "jrc" &&
                    word->effects.reads.test(31);
                const bool plain = word->flow == WordFlow::Next && word->width == 1 &&
                    word->targets.empty() && word->jalr_hint.empty() &&
                    // Keep both halves of a paired REL relocation in the original section order.
                    word->operands.find('%') == std::string::npos;
                const bool slot = plain && !word->effects.delayed_result && !word->effects.transfer_delay &&
                    !word->effects.reads_hilo && !word->effects.writes_hilo && !word->effects.fp_multiply;
                endings.word(at, output.tellp(), ret || compact_return || (plain && (!delay || returning)) ? 4 : 0, slot);
                if (returning || compact_return) endings.finish();
                returning = ret;
                // A compact conditional's following word cannot become a
                // transfer either (the Release 6 forbidden slot).
                delay = word->flow == WordFlow::Jump || word->flow == WordFlow::Conditional ||
                    word->flow == WordFlow::Annulled || word->flow == WordFlow::Call ||
                    word->flow == WordFlow::CompactConditional;
            }
        } else {
            endings.barrier();
            output << label->name << ":\n";
        }
        mark();
        printed = offset;
    }
    output << directives.substr(printed);
}

void FunctionPlanner::print_final_layout(const machine::Function& function,
                                         const BlockTransfers& layout) {
    if (std::ranges::none_of(options_.print_machine_after, [](const auto& point) {
            return point == "final" || point == "all";
        })) return;

    const auto project = [&](const machine::Instruction& value) {
        auto word = value;
        if (word.delay_slot) {
            const auto slot = plan_.data.find(word.delay_slot.get());
            if (slot != plan_.data.end() && slot->second.size() == 1)
                word.delay_slot = std::make_shared<const machine::Instruction>(slot->second.front());
        }
        return word;
    };
    const auto append = [&](std::vector<machine::Instruction>& words, const machine::Instruction& value) {
        const auto data = plan_.data.find(&value);
        if (data != plan_.data.end())
            words.insert(words.end(), data->second.begin(), data->second.end());
        else
            words.push_back(project(value));
    };
    auto dump = function;
    if (dump.frame.program) {
        const auto project_frame = [&](const auto& original, auto& projected) {
            for (std::size_t i = 0; i < original.size(); ++i) {
                if (const auto data = plan_.data.find(&original[i]); data != plan_.data.end())
                    projected[i].local_program =
                        std::make_shared<const std::vector<machine::Instruction>>(data->second);
            }
        };
        project_frame(function.frame.program->prologue, dump.frame.program->prologue);
        project_frame(function.frame.program->epilogue, dump.frame.program->epilogue);
    }
    dump.layout = layout.emitted_blocks;
    for (const auto id : layout.emitted_blocks) {
        const auto& original = function.blocks[id.value].instructions;
        auto& code = dump.blocks[id.value].instructions;
        if (code.empty()) continue;
        const auto& plan = layout.block(id);
        const auto record = [&](std::size_t index, std::vector<machine::Instruction> words) {
            code[index].local_program =
                std::make_shared<const std::vector<machine::Instruction>>(std::move(words));
        };
        for (std::size_t i = 0; i < code.size(); ++i) code[i] = project(original[i]);
        for (const auto& [index, program] : plan.programs) {
            std::vector<machine::Instruction> words;
            for (const auto& word : program.selected) append(words, word);
            if (original[index].opcode == Opcode::Patch) append(words, original[index]);
            record(index, std::move(words));
        }
        for (const auto& [index, call] : plan.calls) {
            std::vector<machine::Instruction> words;
            for (const auto& word : call) append(words, word);
            record(index, std::move(words));
        }
        for (const auto& [index, condition] : plan.conditions) {
            std::vector<machine::Instruction> selected;
            append(selected, condition.compare);
            if (condition.before) append(selected, *condition.before);
            append(selected, *condition.branch);
            if (condition.after) append(selected, *condition.after);
            selected.push_back(condition.label);
            record(index, std::move(selected));
        }
        std::vector<machine::Instruction> words;
        if (plan.return_route == ReturnRoute::InlineFrame) {
            const auto& exit = *plan.epilogue;
            for (const auto& restore : exit.restores) append(words, restore);
            words.push_back(project(exit.transfer));
        } else if (plan.exit_word) {
            words.push_back(project(*plan.exit_word));
            if (plan.edge_result) {
                std::vector<machine::Instruction> slot;
                append(slot, *plan.edge_result);
                if (slot.size() == 1)
                    words.back().delay_slot = std::make_shared<const machine::Instruction>(std::move(slot.front()));
            } else if (!plan.exit_word->delay_slot) {
                words.back().delay_slot = code.back().delay_slot;
            }
        } else {
            if (plan.primary) {
                for (const auto& word : plan.before_exit) append(words, word);
                if (plan.resume && plan.resume->fused_compare && !plan.resume->forward) {
                    machine::SymbolOperand label;
                    label.name = plan.resume_name;
                    words.push_back(control_word(Opcode::LateLabel, {}, {}, std::move(label)));
                }
                auto primary = plan.primary->word;
                primary.delay_slot = code.back().delay_slot;
                words.push_back(std::move(primary));
            }
            if (plan.edge_jump) words.push_back(project(plan.edge_jump->transfer));
        }
        if (plan.fallthrough) words.push_back(project(*plan.fallthrough));
        if (!words.empty()) record(code.size() - 1, std::move(words));

        std::vector<machine::Instruction> stream;
        for (std::size_t i = 0; i < code.size(); ++i) {
            if (plan.moved.contains(i)) continue;
            if (code[i].local_program) {
                stream.push_back(std::move(code[i]));
                if (const auto program = plan.programs.find(i); program != plan.programs.end())
                    i += program->second.consumed - 1;
            } else {
                append(stream, original[i]);
            }
        }
        code = std::move(stream);
    }
    native::MachinePrinter(options_, machine_names(), hir_, diagnostics_)
        .print(native::MachinePoint::Final, dump);
    std::ostringstream issued;
    issued << "  issued " << function.symbol << '\n';
    for (const auto& record : plan_.hazards.code()) {
        if (const auto* label = std::get_if<PlannedLabel>(&record)) {
            issued << "    " << label->name << ":\n";
            continue;
        }
        if (std::holds_alternative<LayoutDirective>(record)) continue;
        const auto& word = std::get<IssuedInstruction>(record);
        issued << "    mips.issued." << word.mnemonic << " (" << word.operands << ")";
        if (word.padding != HazardGap::None) issued << " padding(" << gap_name(word.padding) << ")";
        if (word.effects.may_load) issued << " load";
        if (word.effects.may_store) issued << " store";
        const auto units = [&](std::string_view effect, const auto& mask) {
            if (mask.none()) return;
            issued << ' ' << effect << '(';
            bool first = true;
            for (unsigned i = 0; i < mask.size(); ++i) {
                if (!mask.test(i)) continue;
                if (!first) issued << ',';
                first = false;
                issued << (i < 32 ? gpr_name({i}) : i < 64 ? fpr_name({i}) :
                           i == fcc0.value ? "fcc0" : i == hi_storage.value ? "hi" : "lo");
            }
            issued << ')';
        };
        units("reads", word.effects.reads);
        units("writes", word.effects.writes);
        if (word.form) {
            const auto resources = [&](std::string_view action, const auto& effects) {
                for (const auto& effect : effects) {
                    if (effect.kind == ModelEffect::Kind::Resource && effect.name != "memory")
                        issued << ' ' << action << '(' << effect.name << ')';
                }
            };
            resources("reads", word.form->reads);
            resources("writes", word.form->writes);
        }
        if (word.effects.delayed_result) issued << " delayed(" << word.effects.delayed_result->value << ")";
        for (const auto& r : word.effects.resources)
            issued << (r.writes ? " writes(" : " reads(") << r.resource << '@' << r.stage << ')';
        issued << '\n';
    }
    std::cerr << issued.str();
}

} // namespace cross::mips::detail
