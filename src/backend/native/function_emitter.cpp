// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/function_emitter.hpp"

#include "backend/native/block_profile.hpp"
#include "backend/native/branch_relaxation.hpp"
#include "backend/native/interfaces.hpp"
#include "backend/native/literal_pool.hpp"
#include "backend/native/symbols.hpp"
#include "middle/shrink_wrap.hpp"

#include <algorithm>
#include <bit>

namespace cross::native {

using namespace interfaces;
using machine::Instruction;
using machine::Register;

namespace {

AssemblySymbolVisibility assembly_visibility(hir::SymbolVisibility visibility) {
    switch (visibility) {
    case hir::SymbolVisibility::Default: return AssemblySymbolVisibility::Default;
    case hir::SymbolVisibility::Hidden: return AssemblySymbolVisibility::Hidden;
    case hir::SymbolVisibility::Protected: return AssemblySymbolVisibility::Protected;
    case hir::SymbolVisibility::Internal: return AssemblySymbolVisibility::Internal;
    }
    return AssemblySymbolVisibility::Default;
}

} // namespace

FunctionEmitter::FunctionEmitter(const hir::Module& module, const Subtarget& subtarget,
                                 const CompilerOptions& options, Diagnostics& diagnostics, DebugInfo* debug,
                                 const TargetFacts& facts)
    : hir_(module), subtarget_(subtarget), options_(options), diagnostics_(diagnostics), facts_(facts),
      debug_(debug && debug->active() ? debug : nullptr), format_(subtarget.object_format()),
      cfi_frame_(facts.dwarf_register(facts.stack_pointer), 0,
                 [number = facts.dwarf_register](Register reg) { return number(reg.id); },
                 [](unsigned reg) { return std::to_string(reg); },
                 !options.unwind_records || (debug_ && debug_->frames())),
      audit_writes_(resolved_bool(options, "f.check-machine-writes")) {}

void FunctionEmitter::append(mir::ManagedAssembly& result, const machine::Function& function) {
    out_.str({});
    out_.clear();
    if (!emit_function(function)) return;
    result.functions.push_back(
        {function.source, out_.str(),
         {function.frame.program ? function.frame.program->stack_size + function.frame.program->body_alignment -
                                   function.frame.program->entry_alignment : 0U, function.frame.dynamic_stack},
         false, endings_.take()});
}

std::uint32_t FunctionEmitter::physical(const Register& value) {
    if (value.kind == machine::RegisterKind::Physical) return value.id;
    if (value.id < function_->virtual_register_assignments.size()) {
        if (const auto& assigned = function_->virtual_register_assignments[value.id]) {
            return assigned->value;
        }
    }
    diagnostics_.error(function_->location,
                       "internal error: " + std::string(facts_.name) + " emission met an unallocated virtual register");
    return 0;
}

std::string FunctionEmitter::hex(std::uint64_t value) {
    std::ostringstream out;
    out << "0x" << std::hex << value;
    return out.str();
}

const Register& FunctionEmitter::register_at(const Instruction& instruction, std::size_t index) {
    return std::get<machine::RegisterOperand>(instruction.operands[index]).value;
}

std::uint64_t FunctionEmitter::immediate_at(const Instruction& instruction, std::size_t index) {
    return std::get<machine::ImmediateOperand>(instruction.operands[index]).value;
}

std::string FunctionEmitter::symbol(const machine::SymbolOperand& operand, std::string_view suffix) const {
    const bool local = operand.jump_table || operand.patch_cell ||
                       (operand.label && !hir_.labels.at(operand.label->value).is_global);
    auto text = local && format_ == ObjectFormat::MachO
                    ? operand.name.substr(1) : assembly_symbol(format_, operand.name);
    if (facts_.needs_symbol_quotes && facts_.needs_symbol_quotes(text)) text = '"' + text + '"';
    text += suffix;
    if (operand.addend > 0) text += '+' + std::to_string(operand.addend);
    if (operand.addend < 0) text += std::to_string(operand.addend);
    return text;
}

std::string FunctionEmitter::own_label(std::string_view name) const {
    return assembly_local_prefix(format_) + "cross." + std::string(facts_.label_name) + '.' + stem_ + '.' + std::string(name);
}

std::string FunctionEmitter::block_label(machine::BlockId block) const {
    return own_label("bb." + std::to_string(block.value));
}

std::string FunctionEmitter::branch_target(const machine::Operand& operand) const {
    if (const auto* block = std::get_if<machine::BlockOperand>(&operand)) return block_label(block->target);
    if (const auto* target = std::get_if<machine::SymbolOperand>(&operand)) return symbol(*target);
    const auto id = std::get<machine::ImmediateOperand>(operand).value;
    if (id & island_label_bit) return own_label("island." + std::to_string(id & ~island_label_bit));
    return local_label(id);
}

void FunctionEmitter::line(const std::string& text, bool check) {
    if (records_) records_->instruction(out_, cfi_state_);
    ++emitted_instructions_;
    if (audit_writes_ && check) check_writes(text);
    const auto start = endings_.active() ? out_.tellp() : std::streampos{};
    out_ << '\t' << text << '\n';
    if (endings_.active() && emitted_) {
        const auto& i = *emitted_;
        const bool leave = i.opcode == facts_.leave;
        const bool plain = i.kind == machine::InstructionKind::Target &&
            i.opcode != facts_.jump && i.opcode != facts_.jump_register &&
            i.opcode != facts_.call && i.opcode != facts_.call_register &&
            i.condition_predicate.empty() && !i.local_program && !i.patch &&
            std::ranges::none_of(i.operands, [](const auto& op) {
                return std::holds_alternative<machine::BlockOperand>(op);
            });
        endings_.word(start, out_.tellp(), check && (plain || leave) ? minimum_bytes_ : 0);
        if (leave) endings_.finish();
    }
    if (debug_) debug_->instruction_end(out_);
}

void FunctionEmitter::check_writes(std::string_view text) {
    written_units(text).each([&](std::size_t unit) {
        const auto declares = [&](const std::vector<Register>& registers) {
            return std::any_of(registers.begin(), registers.end(), [&](Register reg) { return physical(reg) == unit; });
        };
        if (!audit_reserved_.contains(unit) && !declares(emitted_->defs) && !declares(emitted_->clobbers)) {
            diagnostics_.error(emitted_->location, std::string(facts_.name) +
                                                       " emission writes undeclared register in '" + std::string(text) + "'");
        }
    });
}

void FunctionEmitter::emit_frame(const Instruction& instruction) {
    const auto* parent = emitted_;
    emitted_ = &instruction;
    const auto& effect = *instruction.frame_effect;
    emit_frame_words(instruction);
    // Consecutive component restores have no rows of their own.
    // End the locations they write before the next instruction.
    if (locations_ && effect.region == machine::FrameRegion::Component &&
        effect.operation == machine::FrameOperation::Restore)
        debug_->variable_locations(out_, locations_->writing(emitting_block_, emitting_index_));
    if (cfi_) {
        auto after = cfi_frame_.after(cfi_state_, effect);
        adjust_frame_state(instruction, after);
        cfi_frame_.transition(out_, cfi_state_, after);
    }
    emitted_ = parent;
}

void FunctionEmitter::leave_locations() {
    if (!locations_) return;
    debug_->variable_locations(out_, locations_->leaving(emitting_block_, emitting_index_,
        [&](unsigned reg) {
            return reg != facts_.dwarf_register(facts_.frame_pointer) &&
                   reg != facts_.dwarf_register(facts_.link_register) &&
                   reg != facts_.dwarf_register(facts_.stack_pointer) &&
                   std::none_of(function_->callee_saved_registers.begin(),
                                function_->callee_saved_registers.end(),
                                [&](machine::PhysicalRegisterId saved) {
                       return facts_.dwarf_register(saved.value) == reg;
                   });
        }));
}

bool FunctionEmitter::emit_function(const machine::Function& function) {
    emitted_instructions_ = 0;
    function_ = &function;
    literals_.clear();
    patch_cells_.clear();
    const auto& entity = hir_.function(function.source);
    emitted_ = nullptr;
    if (audit_writes_) audit_reserved_ = reserved_units(function);
    stem_ = hir::label_stem(entity);
    begin_function(function);
    const auto symbol_name = assembly_symbol(format_, function.symbol);
    const auto section =
        entity.section ? *entity.section
        : own_section(entity, options_)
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
        error, options_.section_group);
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
    begin_endings(function, 1U << alignment);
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
    if (format_ == ObjectFormat::Elf) out_ << ".type " << symbol_name << ",@function\n";
    if (format_ == ObjectFormat::MachO && entity.retain) out_ << ".no_dead_strip " << symbol_name << '\n';
    out_ << symbol_name << ":\n";
    const bool debug_starts = debug_ && tagged_symbol();
    const auto debug_start = debug_starts ? assembly_local_prefix(format_) + "cross.debug.start." + stem_ : symbol_name;
    if (debug_starts) out_ << debug_start << ":\n";
    BlockProfile block_profile(format_ == ObjectFormat::Elf && !options_.profile_sample_use.empty(),
                               subtarget_.abi_info().address_bits > 32);
    const auto profile_label = own_label("profile");
    block_profile.begin(out_, profile_label);
    cfi_ = !entity.naked && (options_.unwind_tables || options_.asynchronous_unwind_tables ||
            (debug_ && debug_->frames())) &&
           assembly_uses_dwarf_cfi(format_);
    cfi_state_ = cfi_frame_.entry();
    const auto body_state = [&] {
        cfi_body_ = cfi_state_;
        if (function.frame.program) {
            for (const auto& instruction : function.frame.program->prologue) {
                if (instruction.frame_effect)
                    cfi_body_ = cfi_frame_.after(cfi_body_, *instruction.frame_effect);
            }
        }
    };
    body_state();
    if (debug_) {
        debug_->begin_function(function);
        debug_->parameter_layouts([&](const hir::Function& callee) -> std::optional<CallLayout> {
            const auto* abi = abi_model(callee.abi, subtarget_.target());
            auto layout = abi ? classify_function(hir_, callee, subtarget_, *abi) : std::nullopt;
            if (!layout) return {};
            return std::move(layout->call);
        }, [this](const std::string& name) -> std::optional<unsigned> {
            if (const auto reg = facts_.unit(name)) return facts_.dwarf_register(*reg);
            return {};
        });
    }
    records_.reset();
    const bool target_tables = options_.unwind_records && options_.unwind_records->format != UnwindFormat::Records;
    if (options_.unwind_records && !target_tables && !entity.naked) {
        records_.emplace(*options_.unwind_records, format_, diagnostics_, function.location,
            facts_.dwarf_register(facts_.stack_pointer), facts_.dwarf_register(facts_.link_register),
            [this](std::string_view name) -> std::optional<unsigned> {
                if (const auto reg = facts_.unit(name)) return facts_.dwarf_register(*reg);
                return {};
            });
        records_->begin(out_, unwind_label_prefix(format_, entity), cfi_body_, options_.asynchronous_unwind_tables);
    }
    const auto start_tables = [&](std::string_view part) {
        if (!target_tables || entity.naked) return;
        const auto label = own_label(part);
        out_ << label << ":\n";
        target_unwind(function, label);
    };
    start_tables("unwind");
    const bool print_cfi = cfi_ && (!options_.unwind_records || (debug_ && debug_->frames()));
    const auto start_cfi = [&] {
        out_ << ".cfi_startproc\n";
        if (abi_model(function.abi, subtarget_.target())->no_caller)
            cfi_frame_.undefined(out_, facts_.dwarf_register(facts_.link_register));
    };
    if (print_cfi) start_cfi();
    // A hardware entry can save machine state above the ordinary frame.
    const auto initial_offset = cfi_state_.stack_offset;
    emit_entry();
    if (cfi_state_.stack_offset != initial_offset) body_state();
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
        VariableLocations::Target target;
        target.resolved = true;
        target.reg = [this, &function](machine::Register value) -> std::optional<unsigned> {
            if (value.kind == machine::RegisterKind::Physical) return facts_.dwarf_register(value.id);
            const auto storage = machine::storage_register(function, value.id);
            return storage ? std::optional{facts_.dwarf_register(storage->value)} : std::nullopt;
        };
        target.spill_location = [this, &function](machine::StackSlotId id) {
            const auto& slot = function.stack_slots[id.value];
            const auto at = slot_place(function, slot);
            if (!at) return DebugLocation{};
            return DebugLocation{DebugLocation::Kind::Memory, facts_.dwarf_register(at->first), at->second,
                                 false, {}, 0, slot.size};
        };
        locations_.emplace(function, std::move(target));
    }
    std::vector<CfiState> block_cfi;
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
                state.saves.emplace_back(facts_.dwarf_register(function.frame.components[at].saved.id),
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
                format_, {own_section(entity, options_) ? ".text.unlikely." + function.symbol
                                              : std::string(".text.unlikely"),
                          AssemblySectionKind::Code, false, false, {}},
                error, options_.section_group);
            if (!cold_section) {
                diagnostics_.error(function.location, error);
                return false;
            }
            block_profile.end(out_);
            if (print_cfi) out_ << ".cfi_endproc\n";
            if (records_) records_->end(out_, symbol_name);
            const auto cold_start = debug_starts ? assembly_local_prefix(format_) + "cross.debug.start.cold." + stem_ : cold_symbol;
            if (debug_) debug_->split_function(out_, cold_start);
            out_ << ".size " << symbol_name << ", .-" << symbol_name << '\n' << *cold_section
                 << "\n.p2align 2\n.type " << cold_symbol << ",@function\n" << cold_symbol << ":\n";
            if (debug_starts) out_ << cold_start << ":\n";
            start_tables("unwind.cold");
            if (records_) records_->begin(out_, unwind_label_prefix(format_, entity) + ".cold", cfi_body_,
                                          options_.asynchronous_unwind_tables);
            if (print_cfi) {
                start_cfi();
                cfi_state_ = cfi_frame_.entry();
            }
            block_profile.begin(out_, profile_label + ".cold");
            cold_part = true;
        }
        endings_.block(*found);
        block_profile.block(block_label(id), *found);
        out_ << block_label(id) << ":\n";
        for (const auto& label : function.labels) {
            if (label.block != id) continue;
            const auto& label_entity = hir_.labels.at(label.label.value);
            out_ << hir::local_label_symbol(hir_, label_entity, assembly_local_prefix(format_)) << ":\n";
            if (!label_entity.is_global) continue;
            const auto label_symbol = assembly_symbol(format_, label_entity.link_symbol);
            out_ << ".globl " << label_symbol << '\n';
            if (format_ == ObjectFormat::MachO) out_ << ".alt_entry " << label_symbol << '\n';
            else out_ << ".type " << label_symbol << ",@function\n";
            out_ << label_symbol << ":\n";
        }
        if (cfi_) {
            cfi_frame_.transition(out_, cfi_state_,
                block_cfi.empty() ? cfi_body_ : block_cfi[id.value]);
        }
        CfiState island_return;
        for (std::size_t at = 0; at < found->instructions.size(); ++at) {
            const auto& instruction = found->instructions[at];
            emitting_block_ = id;
            emitting_index_ = at;
            if (!instruction.debug_continuation) {
                if (locations_) {
                    // A caller's frame is looked up inside its call, where
                    // the callee may already have changed what it clobbers.
                    const bool call = instruction.kind == machine::InstructionKind::Call && !instruction.tail_transfer;
                    debug_->variable_locations(out_, call ? locations_->during_call(id, at) : locations_->before(id, at),
                                               &locations_->writing(id, at));
                }
                if (debug_) {
                    auto location = instruction.location;
                    if (locations_ && locations_->displaced(id, at)) location.moved = true;
                    debug_->row(out_, location, instruction.inline_site);
                }
            }
            emitted_ = &instruction;
            if (instruction.opcode == facts_.label ||
                (!facts_.emits_word(instruction) && instruction.opcode != facts_.debug_anchor &&
                 instruction.opcode != facts_.debug_exit))
                endings_.barrier();
            if (!block_cfi.empty() && instruction.opcode == facts_.label &&
                instruction.operands.size() == 2) {
                if (const auto* target = std::get_if<machine::BlockOperand>(&instruction.operands[1])) {
                    island_return = cfi_state_;
                    cfi_frame_.transition(out_, cfi_state_, block_cfi[target->target.value]);
                } else {
                    cfi_frame_.transition(out_, cfi_state_, island_return);
                }
            }
            if (debug_ && instruction.kind == machine::InstructionKind::Call &&
                (instruction.opcode == facts_.jump || instruction.opcode == facts_.jump_register))
                debug_->call_site(out_, instruction.debug_call, true);
            if (instruction.frame_effect) emit_frame(instruction);
            else emit_target(instruction);
            if (debug_ && (instruction.opcode == facts_.call || instruction.opcode == facts_.call_register))
                debug_->call_site(out_, instruction.debug_call, false,
                    locations_ ? locations_->writing(id, at) : DebugInfo::LocationState{});
        }
    }
    locations_.reset();
    if (print_cfi) out_ << ".cfi_endproc\n";
    if (records_) records_->end(out_, cold_part ? cold_symbol : symbol_name);
    if (debug_) {
        describe_homes(function);
        out_ << debug_->end_function(function.source, debug_start, print_cfi) << ":\n";
    }
    block_profile.end(out_);
    const auto& part = cold_part ? cold_symbol : symbol_name;
    if (format_ == ObjectFormat::Elf) out_ << ".size " << part << ", .-" << part << '\n';
    block_profile.emit(out_);
    emit_tables(function);
    emit_patch_cells(entity);
    return diagnostics_.errors() == 0;
}

// Writable, non-mergeable storage keeps equal initial values independently
// patchable. References from both the code and the sink retain the cell.
void FunctionEmitter::emit_patch_cells(const hir::Function& entity) {
    if (patch_cells_.empty()) return;
    const auto section = ".data.cross.patch." + stem_;
    const auto group = entity.mergeable ? assembly_symbol(format_, entity.link_symbol) : std::string{};
    std::string error;
    const auto directive = assembly_section_directive(format_,
        {section, AssemblySectionKind::WritableData, false, entity.retain, group, true},
        error, options_.section_group);
    if (!directive) {
        diagnostics_.error(entity.location, error);
        return;
    }
    out_ << *directive << '\n';
    for (const auto& [id, inst] : patch_cells_) {
        const auto bytes = inst->patch->field_bits / 8;
        const auto label = patch_cell_label(id, assembly_local_prefix(format_));
        const auto& initial = inst->operands[1];
        out_ << ".p2align " << std::countr_zero(bytes) << '\n' << label << ":\n\t"
             << facts_.data_directives[static_cast<std::size_t>(std::countr_zero(bytes))] << ' '
             << (std::holds_alternative<machine::SymbolOperand>(initial)
                     ? symbol(std::get<machine::SymbolOperand>(initial))
                     : hex(std::get<machine::ImmediateOperand>(initial).value))
             << '\n' << label << ".end:\n";
    }
}

// The label of a literal of `bytes` (4, 8, or 16) with `words`, the
// low and high 64 bits, in the function's literal pool.
std::string FunctionEmitter::literal(const machine::Operand& operand) {
    const auto& value = std::get<machine::LiteralPoolOperand>(operand).value;
    const auto bytes = value.mode.bits / 8U;
    const std::array words{value.value, value.high};
    const auto found = std::find_if(literals_.begin(), literals_.end(), [&](const Literal& entry) {
        return entry.words == words && entry.bytes == bytes;
    });
    const auto index = static_cast<std::size_t>(found - literals_.begin());
    if (found == literals_.end()) literals_.push_back({words, bytes});
    return own_label("literal." + std::to_string(index));
}

// The function's literal pool and jump tables follow it in its
// read-only section: the literals widest first, each aligned to its
// size.
void FunctionEmitter::emit_tables(const machine::Function& function) {
    if (function.jump_tables.empty() && literals_.empty()) return;
    const auto& entity = hir_.function(function.source);
    const auto split = !entity.section && own_section(entity, options_);
    const bool inline_tables = format_ == ObjectFormat::MachO && entity.mergeable;
    if (inline_tables) {
        for (std::size_t index = 0; index < function.jump_tables.size(); ++index)
            emit_jump_table(function, index);
    }
    LiteralPoolSections sections(out_, format_, options_, diagnostics_, function, entity, split);
    for (const unsigned bytes : {16U, 8U, 4U}) {
        for (std::size_t index = 0; index < literals_.size(); ++index) {
            const auto& entry = literals_[index];
            if (entry.bytes != bytes) continue;
            if (!sections.select(bytes, bytes, literal_data_base(options_, bytes))) return;
            const auto directive = facts_.data_directives[bytes == 4 ? 2 : 3];
            out_ << ".p2align " << std::countr_zero(bytes) << '\n' << own_label("literal." + std::to_string(index))
                 << ":\n\t" << directive << ' ' << hex(entry.words[0]) << '\n';
            if (bytes == 16) out_ << '\t' << directive << ' ' << hex(entry.words[1]) << '\n';
        }
    }
    if (inline_tables || function.jump_tables.empty() || !sections.select()) return;
    for (std::size_t index = 0; index < function.jump_tables.size(); ++index) emit_jump_table(function, index);
}

// Frame slots that hold source objects for all of the body.
void FunctionEmitter::describe_homes(const machine::Function& function) {
    // A shrink-wrapped home needs CFI to follow its base across blocks.
    if (!debug_->variables() || !function.frame.program || (function.frame.prologue_block && !cfi_)) return;
    if (cfi_) {
        const auto base = frame_base(function);
        debug_->frame_base(facts_.dwarf_register(base.first), base.second);
    }
    for (std::uint32_t index = 0; index < function.stack_slots.size(); ++index) {
        const auto& slot = function.stack_slots[index];
        // A shared local holds others outside its lifetime.
        if (slot.kind == machine::StackSlotKind::Local && !slot.elided && slot.frame_offset) {
            if (const auto at = slot_place(function, slot))
                debug_->slot_home(index, slot.name, facts_.dwarf_register(at->first), at->second, false, false,
                                  slot.frame_color.has_value());
        }
    }
}

} // namespace cross::native
