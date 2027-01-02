// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/function_plan.hpp"

#include "backend/native/block_profile.hpp"
#include "backend/native/function_code.hpp"
#include "target/mips/relaxation.hpp"

#include <charconv>
#include <cassert>
#include <ranges>
#include <unordered_map>

namespace cross::mips::detail {

static AssemblySymbolVisibility assembly_visibility(
    hir::SymbolVisibility visibility) {
    switch (visibility) {
    case hir::SymbolVisibility::Default:
        return AssemblySymbolVisibility::Default;
    case hir::SymbolVisibility::Hidden:
        return AssemblySymbolVisibility::Hidden;
    case hir::SymbolVisibility::Protected:
        return AssemblySymbolVisibility::Protected;
    case hir::SymbolVisibility::Internal:
        return AssemblySymbolVisibility::Internal;
    }
    return AssemblySymbolVisibility::Default;
}

const FloatLiteral& FunctionPlanner::float_literal(
    const machine::Function& function,
    const machine::ImmediateOperand& immediate) {
    const auto matches = [&](const FloatLiteral& candidate) {
        return candidate.bits == immediate.value &&
               candidate.width == immediate.mode.bits;
    };
    const auto found = std::ranges::find_if(plan_.float_literals, matches);
    if (found != plan_.float_literals.end()) return *found;
    if (plan_.shared_literals) {
        plan_.used_shared_literals = true;
        const auto shared =
            std::ranges::find_if(plan_.shared_literals->floats, matches);
        if (shared != plan_.shared_literals->floats.end()) return *shared;
    }
    const auto index = plan_.float_literals.size();
    plan_.float_literals.push_back(
        {immediate.value, immediate.mode.bits,
         label_prefix(function) + ".float." + std::to_string(index)});
    return plan_.float_literals.back();
}

const IntegerLiteral& FunctionPlanner::integer_literal(
    const machine::Function& function,
    const machine::ImmediateOperand& immediate) {
    const auto matches = [&](const IntegerLiteral& candidate) {
        return candidate.bits == immediate.value;
    };
    const auto found = std::ranges::find_if(plan_.integer_literals, matches);
    if (found != plan_.integer_literals.end()) return *found;
    if (plan_.shared_literals) {
        plan_.used_shared_literals = true;
        const auto shared =
            std::ranges::find_if(plan_.shared_literals->integers, matches);
        if (shared != plan_.shared_literals->integers.end()) return *shared;
    }
    const auto index = plan_.integer_literals.size();
    plan_.integer_literals.push_back(
        {immediate.value,
         label_prefix(function) + ".integer." + std::to_string(index)});
    return plan_.integer_literals.back();
}

// Materialize debug deltas in accepted issue order. In particular, two
// source rows can inherit the same .loc or variable state before a fill
// and need distinct transitions afterwards.
void IssuedDebug::finish(std::ostringstream& directives, std::span<PlannedCode> code) {
    std::vector<const IssuedInstruction*> order;
    for (const auto& item : code) {
        if (const auto* word = std::get_if<IssuedInstruction>(&item)) {
            entries_[word->debug_mark].present = true;
            if (word->padding == HazardGap::None) order.push_back(word);
        }
    }

    // Each inversion crosses a physical write that the source-order
    // location state either assumes has run, or assumes is still pending.
    const auto cross = [&](const IssuedInstruction& word, const WordEffects& effects) {
        auto& row = entries_[word.debug_mark].row;
        if (!row || !row->locations) return;
        using Kind = native::DebugLocation::Kind;
        const auto stale = [&](auto&& self, const native::DebugLocation& place) -> bool {
            if (place.kind == Kind::Composite)
                return std::ranges::any_of(place.pieces, [&](const auto& piece) { return self(self, piece); });
            if (effects.may_store && (place.kind == Kind::Memory || place.kind == Kind::LocalSlot)) return true;
            return (place.kind == Kind::Register || place.kind == Kind::Memory) && effects.writes.test(place.reg);
        };
        auto valid = std::make_shared<State>(*row->locations);
        std::erase_if(*valid, [&](const auto& binding) { return stale(stale, binding.second); });
        row->locations = std::move(valid);
    };
    auto slots = order;
    for (std::size_t i = 1; i < slots.size(); ++i) {
        for (auto j = i; j && slots[j]->debug_mark < slots[j - 1]->debug_mark; --j) {
            cross(*slots[j], slots[j - 1]->effects);
            cross(*slots[j - 1], slots[j]->effects);
            std::swap(slots[j], slots[j - 1]);
        }
    }

    const auto ordinary = std::move(directives).str();
    directives.str({});
    std::size_t slot = 0;
    std::size_t printed = 0;
    std::shared_ptr<const State> shown;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        const auto offset = static_cast<std::size_t>(entries_[i].offset);
        directives << std::string_view(ordinary).substr(printed, offset - printed);
        printed = offset;
        const auto source = slot < slots.size() && slots[slot]->debug_mark == i ? order[slot++]->debug_mark : i;
        auto& entry = entries_[source];
        if (entry.fixed) entry.fixed(directives);
        if (entry.row && entry.present) {
            const auto& row = *entry.row;
            if (shown != row.locations) {
                if (row.locations) info_->variable_locations(directives, *row.locations);
                else info_->variable_locations(directives, {});
                shown = row.locations;
            }
            info_->row(directives, row.location, row.site);
        }
        entry.materialized = directives.tellp();
        if (entry.row && entry.present) info_->instruction_end(directives);
        for (const auto& [first, last] : entry.frame)
            directives << frames_.view().substr(first, last - first);
    }
    directives << std::string_view(ordinary).substr(printed);
    for (auto& item : code) {
        if (auto* word = std::get_if<IssuedInstruction>(&item))
            word->directive_offset = entries_[word->debug_mark].materialized;
        else if (auto* label = std::get_if<PlannedLabel>(&item))
            label->directive_offset = entries_[label->debug_mark].materialized;
    }
}

// Save the instruction's position among directives and source rows.
void FunctionPlanner::append_word(IssuedInstruction word) {
    if (plan_.records) plan_.records->instruction(plan_.directives, plan_.cfi_state);
    word.block = {plan_.emitting_block};
    auto issued = plan_.hazards.append(std::move(word));
    for (auto& record : issued) {
        if (plan_.probe_map) {
            plan_.probe_map->block(plan_.directives, std::exchange(plan_.block_probes, {}));
            if (&record == &issued.back()) {
                plan_.probe_map->block(plan_.directives, std::exchange(plan_.edge_probes, {}), true);
                if (const auto* call = std::exchange(plan_.probe_call, nullptr))
                    plan_.probe_map->call(plan_.directives, call->call_probe,
                                          call->inline_site, call->probe_callee);
            }
        }
        auto& placed = std::get<IssuedInstruction>(record);
        if (plan_.issued_debug) {
            const std::streamoff offset = plan_.directives.tellp();
            placed.directive_offset = offset;
            placed.debug_mark = plan_.issued_debug->word(offset, plan_.pending_location, plan_.pending_site,
                                                         placed.padding != HazardGap::None);
        } else {
            if (debug_) debug_->row(plan_.directives, plan_.pending_location, plan_.pending_site);
            placed.directive_offset = plan_.directives.tellp();
            if (debug_) debug_->instruction_end(plan_.directives);
        }
    }
}

bool FunctionPlanner::writes_hilo(std::string_view opcode) const {
    // MUL leaves HI and LO unpredictable; Release 6 has neither.
    if (release6(subtarget_)) return false;
    return opcode == "mul" || opcode == "mult" || opcode == "multu" ||
           opcode == "dmult" || opcode == "dmultu" ||
           opcode == "div" || opcode == "divu" ||
           opcode == "ddiv" || opcode == "ddivu" ||
           opcode == "mthi" || opcode == "mtlo" ||
           opcode == "madd" || opcode == "maddu" ||
           opcode == "msub" || opcode == "msubu";
}

bool FunctionPlanner::memory_load(std::string_view opcode) {
    return opcode == "lb" || opcode == "lbu" || opcode == "lh" ||
           opcode == "lhu" || opcode == "lw" || opcode == "lwu" ||
           opcode == "ld" || opcode == "lq" || opcode == "lwc1" || opcode == "ldc1" ||
           opcode == "ll" || opcode == "lld" ||
           opcode == "lwpc" || opcode == "lwupc" || opcode == "ldpc";
}

std::optional<std::string> FunctionPlanner::register_operand(
    std::string_view operands, std::size_t wanted) {
    std::size_t current = 0;
    for (std::size_t offset = 0; offset < operands.size(); ++offset) {
        if (operands[offset] != '$') continue;
        const auto begin = offset + 1;
        auto end = begin;
        while (end < operands.size()) {
            const auto ch = static_cast<unsigned char>(operands[end]);
            if (!std::isalnum(ch) && ch != '_') break;
            ++end;
        }
        if (current++ == wanted) {
            return std::string(operands.substr(begin, end - begin));
        }
        offset = end == 0 ? end : end - 1;
    }
    return std::nullopt;
}

const InstructionEntry& FunctionPlanner::machine_form(
    const machine::Instruction& instruction) const {
    return subtarget_.target().instructions.at(
        std::get<machine::ImmediateOperand>(instruction.operands.front())
            .value);
}

// The ISA level of a function's `.set` directive: the CPU's, except
// that MIPS II code with odd single-precision registers, which MIPS II
// lacks, leaves the ISA to the assembler's CPU.
std::string_view FunctionPlanner::set_level() const {
    static constexpr std::array<std::pair<Feature, std::string_view>, 11> levels{{
        {Feature::Mips64r6, "mips64r6"}, {Feature::Mips32r6, "mips32r6"},
        {Feature::Mips64r2, "mips64r2"}, {Feature::Mips64, "mips64"},
        {Feature::Mips5, "mips5"},       {Feature::Mips4, "mips4"},
        {Feature::Mips3, "mips3"},       {Feature::Mips32r2, "mips32r2"},
        {Feature::Mips32, "mips32"},     {Feature::Mips2, "mips2"},
        {Feature::Mips1, "mips1"}}};
    for (const auto& [feature, name] : levels) {
        if (!subtarget_.has_feature(feature)) continue;
        if (feature == Feature::Mips2 && odd_single_fprs(subtarget_)) return {};
        return name;
    }
    return "mips1";
}

// Whether ISA level `level` has `feature` through its prerequisites.
bool FunctionPlanner::level_gives(std::string_view level, std::string_view feature) const {
    if (level == feature) return true;
    for (const auto& item : subtarget_.target().subtargets->features) {
        if (item.name != level) continue;
        return std::any_of(item.prerequisites.begin(), item.prerequisites.end(),
                           [&](std::string_view next) {
                               return level_gives(next, feature);
                           });
    }
    return false;
}

// Whether the function's ISA level lacks `entry`, which the CPU then
// has through an extension such as Allegrex's: the form is a word, as
// an assembler of that level needs.
bool FunctionPlanner::extension_entry(const ModelInstruction& entry) const {
    auto level = set_level();
    if (level.empty()) level = "mips2";
    return !entry.features.empty() &&
        std::none_of(entry.features.begin(), entry.features.end(),
                     [&](const std::string& feature) {
                         return level_gives(level, feature);
                     });
}

void FunctionPlanner::emit_machine_form(const machine::Function& function,
                       const machine::Instruction& value, std::string_view branch_target) {
    const auto& form = machine_form(value);
    const auto& entry = registry_entry(subtarget_.target(), form);
    std::vector<std::string> texts;
    std::vector<std::uint64_t> immediates(form.operands.size());
    std::vector<std::int64_t> numbers, bases;
    std::optional<std::string_view> output;
    std::optional<machine::Register> transpose;
    std::size_t next = 1;
    for (const auto& field : form.operands) {
        if (field.allow_label && !field.symbolic_label) {
            texts.emplace_back(branch_target);
            numbers.push_back(0);
            bases.push_back(0);
            continue;
        }
        const auto& operand = value.operands.at(next++);
        std::int64_t number = 0, base = 0;
        if (const auto* r = std::get_if<machine::RegisterOperand>(&operand)) {
            const auto id = r->value.kind == machine::RegisterKind::Physical
                ? machine::PhysicalRegisterId{r->value.id} : *machine::storage_register(function, r->value.id);
            const bool floating = field.register_class == "floating";
            if (floating && field.allow_memory) {
                transpose = machine::Register::physical_register(id, machine::i32);
                ++next;
                texts.emplace_back("$v24");
                numbers.push_back(24);
                bases.push_back(0);
                continue;
            }
            const auto name = !floating ? gpr_name(id) : subtarget_.has_feature(Feature::Rsp)
                ? rsp_names[id.value - fpr_physical_base] : fpr_name(id);
            number = floating ? id.value - fpr_physical_base : id.value;
            if (field.allow_memory) {
                base = number;
                number = static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(value.operands.at(next++)).value);
                texts.push_back(memory(number, name));
            } else {
                texts.push_back(reg_name(name));
                if (field.role != InstructionOperandRole::Input) output = name;
                if (field.role == InstructionOperandRole::InOut) ++next;
            }
        } else if (const auto* symbol = std::get_if<machine::SymbolOperand>(&operand)) {
            texts.push_back(assembly_symbol(symbol->name));
        } else {
            const auto& imm = std::get<machine::ImmediateOperand>(operand);
            const unsigned shift = imm.mode.bits && imm.mode.bits < 64 ? 64 - imm.mode.bits : 0;
            number = imm.is_signed ? static_cast<std::int64_t>(imm.value << shift) >> shift :
                                     static_cast<std::int64_t>(imm.value);
            immediates[texts.size()] = static_cast<std::uint64_t>(number);
            const auto text = imm.is_signed ? std::to_string(number) : std::to_string(imm.value);
            texts.push_back(std::string(field.assembly_immediate_prefix) + text);
        }
        numbers.push_back(number);
        bases.push_back(base);
    }
    std::string operands;
    const auto append_operand = [&](std::string_view text) {
        if (!operands.empty()) operands += ',';
        operands += text;
    };
    for (unsigned slot = 0, position = 0; slot < entry.operands.size(); ++slot) {
        const auto& operand = entry.operands[slot];
        if (operand.name.empty()) {
            append_operand(operand.spelling);
        } else if (const auto repeat = std::ranges::find(form.repeated_registers, slot,
                       &std::pair<unsigned, unsigned>::first);
                   repeat != form.repeated_registers.end()) {
            append_operand(texts[repeat->second]);
        } else if (position < texts.size()) {
            append_operand(texts[position++]);
        }
    }
    for (const auto& relation : form.register_constraints) {
        auto sum = relation.constant;
        for (const auto& [index, negated] : relation.terms)
            sum += negated ? -numbers[index] : numbers[index];
        if (!relation.holds(sum)) {
            diagnostics_.error(value.location, "allocated MIPS instruction '" +
                std::string(form.name) + "' violates its register constraints");
            return;
        }
    }
    for (const auto& group : form.distinct) {
        for (auto i = group.begin(); i != group.end(); ++i) {
            for (auto j = group.begin(); j != i; ++j) {
                const auto number = [&](unsigned index) {
                    const auto& field = form.operands[index];
                    if (field.allow_memory) return bases[index];
                    return numbers[index] + (field.register_class == "floating" ? fpr_physical_base : 0);
                };
                if (number(*i) != number(*j)) continue;
                diagnostics_.error(value.location, "allocated MIPS instruction '" +
                    std::string(form.name) + "' needs distinct registers");
                return;
            }
        }
    }
    // A naked function writes only its contract's registers.
    if (plan_.naked_writable) {
        std::vector<std::string> written;
        if (output) written.emplace_back(*output);
        for (const auto name : form.implicit_writes) {
            if (find_register(subtarget_.target(), name)) written.emplace_back(name);
        }
        audit_naked_registers(written, form.assembly_mnemonic, operands);
    }
    std::optional<std::uint32_t> word;
    if (extension_entry(entry) && branch_target.empty() && !subtarget_.has_feature(Feature::Rsp)) {
        // The entry's operands in order: literals, the form's operands,
        // and the defaults of those it leaves out.
        std::vector<std::int64_t> values(entry.operands.size());
        std::vector<std::int64_t> entry_bases(entry.operands.size());
        std::size_t position = 0;
        for (std::size_t slot = 0; slot < entry.operands.size(); ++slot) {
            const auto& operand = entry.operands[slot];
            if (operand.name.empty()) {
                values[slot] = static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(value.operands.at(next++)).value);
            } else if (const auto repeat = std::ranges::find(form.repeated_registers, slot,
                           &std::pair<unsigned, unsigned>::first);
                       repeat != form.repeated_registers.end()) {
                values[slot] = numbers[repeat->second];
            } else if (position < numbers.size()) {
                values[slot] = numbers[position];
                entry_bases[slot] = bases[position];
                ++position;
            } else if (operand.default_operand) {
                values[slot] = values[std::get<machine::ImmediateOperand>(value.operands.at(next++)).value];
            } else {
                values[slot] = static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(value.operands.at(next++)).value);
            }
        }
        word = encode_entry(entry, values, entry_bases);
    }
    // The transpose unit changes one halfword of each of eight registers.
    // The language operand names the first vector of their DMEM image.
    const auto group = [&](bool load) {
        for (unsigned i = 0; i < 8; ++i) {
            const auto reg = machine::Register::physical_register({fpr_physical_base + 24 + i}, machine::i128);
            machine::Instruction transfer;
            transfer.location = value.location;
            transfer.uses = {*transpose};
            if (load) transfer.defs.push_back(reg);
            else transfer.uses.push_back(reg);
            transfer.may_load = load;
            transfer.may_store = !load;
            transfer.has_side_effects = true;
            instruction(transfer, load ? "lqv" : "sqv", reg_name(rsp_names[24 + i]) +
                ",0," + memory(i * 16, gpr_name({transpose->id})));
        }
    };
    if (transpose) group(true);
    instruction(value, form.assembly_mnemonic, operands, false, word, &form, immediates);
    if (transpose && form.assembly_mnemonic == "ltv") group(false);
    // Immediate coprocessor register numbers have no allocation unit.
    // The transfer delay applies to the allocated result.
    const auto hazard = [&](std::string_view name) {
        return std::ranges::find(entry.hazards, name) != entry.hazards.end();
    };
    if (output && ((!subtarget_.has_feature(Feature::LoadInterlocks) &&
                    !hazard_load(form.assembly_mnemonic) && hazard("load")) ||
                   (!subtarget_.has_feature(Feature::FpuTransferInterlocks) &&
                    hazard("from-coprocessor")))) {
        mark_delayed_result(*output);
    }
}

// A naked function has no frame: every value it computes must be in a
// register, and no instruction may address a stack slot.
bool FunctionPlanner::check_naked_storage(const machine::Function& function) {
    bool valid = true;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            // Object lifetimes emit nothing.
            if (decode_opcode(instruction.opcode) ==
                    Opcode::LifetimeStart ||
                decode_opcode(instruction.opcode) ==
                    Opcode::LifetimeEnd) {
                continue;
            }
            const bool slot = std::any_of(
                instruction.operands.begin(), instruction.operands.end(),
                [](const machine::Operand& operand) {
                    return std::holds_alternative<
                        machine::StackSlotOperand>(operand);
                });
            // HI/LO dependency tokens are not storage.
            const auto unassigned = [&](const machine::Register& value) {
                return value.kind == machine::RegisterKind::Virtual &&
                       (value.id >=
                            function.virtual_register_assignments.size() ||
                        !function.virtual_register_assignments[value.id]) &&
                       !(value.mode == machine::i1 &&
                         function.virtual_register_classes[value.id] ==
                             machine::VirtualRegisterClass::Memory);
            };
            if (slot ||
                std::any_of(instruction.defs.begin(),
                            instruction.defs.end(), unassigned) ||
                std::any_of(instruction.uses.begin(),
                            instruction.uses.end(), unassigned)) {
                // The first value is enough to locate the shortage.
                diagnostics_.error(
                    instruction.location,
                    slot ? "a naked function cannot use stack storage"
                         : "a naked function value needs a register; "
                           "declare more registers in its clobber "
                           "contract");
                return false;
            }
        }
    }
    return valid;
}

// Registers a naked function may write: its declared clobbers, its
// interface, and its hard-bound objects.
std::unordered_set<std::string> FunctionPlanner::naked_registers(
    const machine::Function& function) const {
    const auto& entity = hir_.function(function.source);
    std::unordered_set<std::string> result{"zero"};
    for (const auto& name : entity.clobbers) result.insert(name);
    if (entity.result_location) result.insert(*entity.result_location);
    for (const auto& parameter : entity.parameters) {
        if (parameter.physical_location) {
            result.insert(*parameter.physical_location);
        }
    }
    // Selected instructions also name the physical temporaries used by
    // their expansion. Only source bindings grant permission to write.
    const auto body = std::ranges::find(managed_.functions, function.source,
                                        &mir::ManagedFunction::source);
    if (body != managed_.functions.end()) {
        for (const auto& slot : body->slots) {
            if (slot.physical_location) result.insert(*slot.physical_location);
        }
    }
    return result;
}

// Registers an emitted instruction writes implicitly or through its
// first operand. Explicit coprocessor writes belong to the program.
std::vector<std::string> FunctionPlanner::written_registers(
    std::string_view opcode, std::string_view operands) const {
    if (opcode == "jal" || opcode == "bal" || opcode == "bgezal" ||
        opcode == "bltzal") {
        return {"ra"};
    }
    if (writes_hilo(opcode)) return {"hi", "lo"};
    if (opcode.starts_with("c.")) return {"fcsr"};
    if (hazard_store(opcode) || control_transfer(opcode) ||
        opcode == "nop" || opcode == "ehb" || opcode == "sync" ||
        opcode == "cache" || opcode == "break" ||
        opcode == "syscall" || opcode.starts_with("tlb") ||
        opcode == "mtc0" || opcode == "dmtc0" || opcode == "ctc1") {
        return {};
    }
    const auto destination = register_operand(
        operands, opcode == "mtc1" || opcode == "dmtc1" ? 1 : 0);
    if (!destination) return {};
    return {*destination};
}

void FunctionPlanner::audit_naked_write(std::string_view opcode,
                       std::string_view operands) {
    if (!plan_.naked_writable) return;
    audit_naked_registers(written_registers(opcode, operands), opcode,
                          operands);
}

void FunctionPlanner::audit_naked_registers(const std::vector<std::string>& written,
                           std::string_view opcode,
                           std::string_view operands) {
    for (const auto& name : written) {
        if (plan_.naked_writable->contains(name)) continue;
        diagnostics_.error(
            plan_.function_location,
            "naked function writes '$" + name + "' in '" +
                std::string(opcode) + ' ' + std::string(operands) +
                "', outside its clobber contract");
        plan_.naked_writable->insert(name);
    }
}

// Hazard event classes of an emitted mnemonic.
bool FunctionPlanner::hazard_load(std::string_view opcode) {
    return memory_load(opcode) || opcode == "lwl" || opcode == "lwr" ||
           opcode == "ldl" || opcode == "ldr";
}

bool FunctionPlanner::hazard_store(std::string_view opcode) {
    return opcode == "sb" || opcode == "sh" || opcode == "sw" ||
           opcode == "sd" || opcode == "sq" || opcode == "swc1" || opcode == "sdc1" ||
           opcode == "sc" || opcode == "scd" || opcode == "swl" ||
           opcode == "swr" || opcode == "sdl" || opcode == "sdr";
}

bool FunctionPlanner::in_hazard_event(std::string_view opcode, HazardEvent event) {
    switch (event) {
    case HazardEvent::Instruction: return true;
    case HazardEvent::Load: return hazard_load(opcode);
    case HazardEvent::Store: return hazard_store(opcode);
    case HazardEvent::Cache: return opcode == "cache";
    case HazardEvent::Coprocessor:
        return opcode.find('.') != std::string_view::npos ||
               opcode.ends_with("c0") || opcode.ends_with("c1") ||
               opcode.starts_with("bc1") || opcode.starts_with("tlb") ||
               opcode == "eret" || opcode == "cache";
    }
    return false;
}

bool FunctionPlanner::control_transfer(std::string_view opcode) {
    return (opcode.starts_with('b') && opcode != "break") ||
           opcode.starts_with('j') || opcode == "eret";
}

// Defines a label that code may reach other than from the instruction
// before it.
void FunctionPlanner::code_label(std::string_view name, bool external_entry) {
    const std::streamoff offset = plan_.directives.tellp();
    const auto mark = plan_.issued_debug ? plan_.issued_debug->mark(offset) : 0;
    plan_.hazards.place_label(std::string(name), external_entry, offset, mark);
}

bool FunctionPlanner::issued_field_boundaries(IssuedInstruction& word) {
    if (word.operands.empty()) return true;
    bool quoted = false, escaped = false;
    unsigned parentheses = 0;
    std::size_t begin = 0;
    for (std::size_t i = 0; i < word.operands.size(); ++i) {
        const char c = word.operands[i];
        if (escaped) { escaped = false; continue; }
        if (quoted && c == '\\') escaped = true;
        else if (c == '"') quoted = !quoted;
        else if (!quoted) {
            if (c == '(') ++parentheses;
            if (c == ')') {
                if (!parentheses) return false;
                --parentheses;
            }
            if (c == ',' && !parentheses) {
                if (i == begin) return false;
                word.field_ends.push_back(i);
                begin = i + 1;
            }
        }
    }
    if (quoted || parentheses || begin == word.operands.size()) return false;
    word.field_ends.push_back(word.operands.size());
    return true;
}

bool FunctionPlanner::issued_fields_match(const IssuedInstruction& word, const ModelInstruction& form) {
    if (word.field_ends.size() > form.operands.size()) return false;
    for (std::size_t i = 0; i < word.field_ends.size(); ++i) {
        const auto text = word.field(i);
        const auto& field = form.operands[i];
        if (text.empty()) return false;
        if (field.type.kind == OperandKind::Register && text.front() != '$') return false;
        if (field.type.kind == OperandKind::Memory &&
            (!text.ends_with(')') || text.rfind("($") == text.npos)) return false;
    }
    return std::ranges::all_of(std::span(form.operands).subspan(word.field_ends.size()),
        [](const auto& field) { return field.default_operand || field.default_value; });
}

void FunctionPlanner::resolve_form_accesses(WordEffects& effects, const InstructionEntry& form,
                                  std::span<const std::uint64_t> immediates) {
    const auto immediate = [&](unsigned index) {
        return index < immediates.size() ? immediates[index] : 0;
    };
    const auto collect = [&](const HazardFact& fact, bool writes) {
        if (fact.when_operand &&
            std::ranges::find(fact.when_values, immediate(*fact.when_operand)) ==
                fact.when_values.end()) return;
        auto name = std::string(fact.resource);
        if (fact.operand) name += '.' + std::to_string(immediate(*fact.operand));
        effects.resources.push_back({std::move(name), plan_.hazards.stage_of(fact), writes});
    };
    for (const auto& fact : form.hazard_uses) collect(fact, false);
    for (const auto& fact : form.hazard_writes) collect(fact, true);
}

void FunctionPlanner::mark_delayed_result(std::string_view name) {
    plan_.hazards.finish_delayed_result(physical_register_id(name));
}

WordEffects FunctionPlanner::word_effects(const machine::Instruction& selected, std::string_view opcode,
                         bool defer_load_delay) const {
    WordEffects effects;
    for (const auto event : {HazardEvent::Instruction, HazardEvent::Load,
                             HazardEvent::Store, HazardEvent::Cache,
                             HazardEvent::Coprocessor}) {
        effects.events.set(static_cast<unsigned>(event), in_hazard_event(opcode, event));
    }
    const auto collect = [&](const auto& regs, auto& units) {
        for (auto reg : regs)
            allocated_register_units(subtarget_, *plan_.issued_function, reg, true, [&](unsigned unit) {
                if (unit < units.size()) units.set(unit);
                if (unit < fpr_physical_base && reg.mode == machine::i128) units.set(high_gpr + unit);
            });
    };
    collect(selected.uses, effects.reads);
    collect(selected.defs, effects.writes);
    collect(selected.clobbers, effects.writes);
    // An ordering effect (e.g. CACHE) is wider than the class of
    // instructions that writes a pipeline resource on an actual store.
    effects.may_load = selected.may_load || effects.in(HazardEvent::Load);
    effects.may_store = selected.may_store || effects.in(HazardEvent::Store);
    effects.ordinary_load = selected.may_load && !effects.may_store && !selected.is_volatile_access &&
        !selected.has_side_effects && !selected.may_trap && !selected.patch;
    const bool loads = !subtarget_.has_feature(Feature::LoadInterlocks);
    const bool transfers = !subtarget_.has_feature(Feature::FpuTransferInterlocks);
    if (loads || transfers) {
        const bool from_fpu = transfers &&
            (opcode == "mfc1" || opcode == "dmfc1" || opcode == "cfc1");
        const bool to_fpu = transfers && (opcode == "mtc1" || opcode == "dmtc1");
        effects.transfer_delay = from_fpu || to_fpu || opcode == "mfc0" || opcode == "dmfc0";
        const bool load = loads && ((!defer_load_delay && hazard_load(opcode)) ||
                                   opcode == "mfc0" || opcode == "dmfc0");
        if ((load || from_fpu || to_fpu) && !selected.defs.empty()) {
            if (const auto id = storage_id(*plan_.issued_function, selected.defs.front()); id && *id < 64)
                effects.delayed_result = machine::PhysicalRegisterId{*id};
        }
    }
    effects.writes_fcsr = transfers && opcode == "ctc1";
    if (!subtarget_.has_feature(Feature::FpuCompareInterlocks)) {
        effects.reads_fcc = opcode.starts_with("bc1") || opcode == "cfc1" ||
            opcode.starts_with("movt") || opcode.starts_with("movf");
        effects.writes_fcc = opcode.starts_with("c.");
    }
    if (!subtarget_.has_feature(Feature::HiloInterlocks)) {
        effects.reads_hilo = opcode == "mfhi" || opcode == "mflo";
        effects.writes_hilo = writes_hilo(opcode);
    }
    effects.fp_multiply = subtarget_.has_feature(Feature::Fix4300) &&
        (opcode == "mul.s" || opcode == "mul.d" || opcode == "mul.ps");
    return effects;
}

IssuedInstruction FunctionPlanner::issued_word(std::string_view opcode, std::string_view operands) {
    IssuedInstruction word;
    const auto identity = issued_opcodes_.find(opcode);
    if (identity == issued_opcodes_.end()) {
        diagnostics_.error(plan_.function_location, "unregistered issued MIPS opcode '" + std::string(opcode) + "'");
        return word;
    }
    word.opcode = identity->second;
    word.mnemonic = identity->first;
    word.operands = operands;
    const auto& table = *model_registry().instruction_table(subtarget_.target().architecture);
    if (issued_field_boundaries(word)) {
        if (const auto forms = table.forms.find(opcode); forms != table.forms.end()) {
            for (auto i : forms->second) {
                const auto& candidate = table.entry(i);
                if (candidate.compressed || !issued_fields_match(word, candidate)) continue;
                if (!word.form) word.form = &candidate;
                if (!subtarget_.has_feature(Feature::Rsp)) break;
                // MTC2 on the RSP has no coprocessor condition hazard.
                if (std::ranges::find(candidate.features, "rsp") != candidate.features.end()) {
                    word.form = &candidate;
                    break;
                }
            }
        }
    }
    if (!word.form) {
        diagnostics_.error(plan_.function_location, "invalid issued operands for '" + std::string(opcode) +
                           " " + word.operands + "'");
    } else {
        word.flow = word_flow(*word.form);
        if (!word.field_ends.empty() && word.form->operands[word.field_ends.size() - 1].type.kind == OperandKind::Label)
            word.targets.emplace_back(word.field(word.field_ends.size() - 1));
    }
    return word;
}

static std::optional<machine::PhysicalRegisterId> issued_storage(std::string_view name) {
    if (name == "hi") return hi_storage;
    if (name == "lo") return lo_storage;
    if (name == "hi1") return machine::PhysicalRegisterId{hi1_storage};
    if (name == "lo1") return machine::PhysicalRegisterId{lo1_storage};
    if (name == "sa") return machine::PhysicalRegisterId{sa_storage};
    for (unsigned i = 0; i < rsp_resources.size(); ++i)
        if (name == rsp_resources[i]) return machine::PhysicalRegisterId{rsp_storage + i};
    return physical_register_id(name);
}

// Read the encoded form's effects independently of the scheduler's
// Machine IR effects, including implicit registers and paired FPRs.
IssuedRegisters issued_registers(const Subtarget& subtarget, const IssuedInstruction& word,
                                 const ModelInstruction& form) {
    IssuedRegisters result;
    // LI and DLI are immediate materializers whose assembler macros
    // expand into ordinary writes to their first operand.
    if ((word.mnemonic == "li" || word.mnemonic == "dli") && !word.field_ends.empty()) {
        const auto reg = word.field(0);
        if (reg.starts_with('$'))
            if (auto id = gpr_id(reg.substr(1)); id && id->value != 0) result.writes.set(id->value);
    }
    const auto add = [&](std::string_view name, unsigned bits, auto& units) {
        const auto id = issued_storage(name);
        if (!id || id->value == 0 || id->value >= units.size()) return;
        units.set(id->value);
        if (bits == 128 && id->value < fpr_physical_base) units.set(high_gpr + id->value);
        if (bits == 64 && id->value >= fpr_physical_base && id->value < fcc0.value &&
            (id->value & 1U) == 0 && occupies_fpr_pair(subtarget, bits))
            units.set(id->value + 1U);
    };
    const auto add_operand = [&](unsigned index, auto& units) {
        const auto& field = form.operands[index];
        if (index >= word.field_ends.size() && field.default_operand) index = *field.default_operand;
        if (index >= word.field_ends.size() || field.type.kind != OperandKind::Register) return;
        const auto name = word.field(index);
        if (name.starts_with('$'))
            add(name.substr(1), field.type.widths.size() == 1 ? field.type.widths.front().bits : 0, units);
    };
    const auto collect = [&](const std::vector<ModelEffect>& effects, std::string_view condition, auto& units) {
        for (const auto& effect : effects) {
            using Kind = ModelEffect::Kind;
            // FCC0 has its own Machine IR storage. Other FCSR state is a
            // scheduling resource, as are the additional explicit FCC fields.
            if (effect.kind == Kind::Resource) {
                if (effect.name == "fcsr" &&
                    std::ranges::find(form.hazards, condition) != form.hazards.end() &&
                    (form.operands.empty() || form.operands.front().name != "cc" ||
                     word.field(0) == "$fcc0" || word.field(0) == "$0" || word.field(0) == "0"))
                    units.set(fcc0.value);
            } else if (effect.kind == Kind::Operand) add_operand(effect.operand, units);
            else add(effect.name, 0, units);
        }
    };
    collect(form.writes, "condition-write", result.writes);
    collect(form.reads, "condition-read", result.reads);
    // A partial vector write leaves the other lanes untouched. It
    // orders with earlier writes but does not wait for their results.
    if (!subtarget.has_feature(Feature::Rsp))
        for (const auto index : form.keeps) add_operand(index, result.reads);
    for (std::size_t i = 0; i < word.field_ends.size(); ++i) {
        if (form.operands[i].type.kind != OperandKind::Memory) continue;
        const auto text = word.field(i);
        for (auto at = text.find('$'); at != text.npos; at = text.find('$', at + 1))
            add(text.substr(at + 1, text.find_first_of("(),+", at + 1) - at - 1), 0, result.reads);
    }
    return result;
}

void FunctionPlanner::instruction(const machine::Instruction& selected, std::string_view opcode,
                 std::string_view operands,
                 bool defer_load_delay,
                 std::optional<std::uint32_t> encoding,
                 const InstructionEntry* form,
                 std::span<const std::uint64_t> immediates) {
    if (unavailable_.contains(opcode)) diagnose_unavailable(opcode);

    auto word = issued_word(opcode, operands);
    if (word.mnemonic.empty()) return;
    word.encoding = encoding;
    if (selected.opcode == Opcode::LateJalr && !selected.operands.empty()) {
        if (const auto* symbol = std::get_if<machine::SymbolOperand>(&selected.operands.back()))
            word.jalr_hint = symbol_expression(*symbol);
    }
    word.effects = word_effects(selected, opcode, defer_load_delay);
    if (selected.opcode == Opcode::DataVor || selected.opcode == Opcode::DataVxor ||
        selected.opcode == Opcode::DataVnxor)
        word.effects.writes.set(rsp_storage + 2);
    if (word.form && audit_writes_) {
        const auto has_feature = [&](const std::string& name) { return subtarget_.has_feature(name); };
        // Some CPUs provide these instructions as extensions to their
        // base ISA. Their encodings and register effects are unchanged.
        const bool cpu_extension =
            ((opcode == "rotr" || opcode == "rotrv") && subtarget_.has_feature(Feature::Rotate)) ||
            ((opcode == "movn" || opcode == "movz") && subtarget_.has_feature(Feature::CondMove));
        const auto enabled = [&](const auto& model) {
            return (cpu_extension || model.features.empty() || std::ranges::any_of(model.features, has_feature)) &&
                std::ranges::none_of(model.excludes, has_feature);
        };
        const auto* actual_form = word.form;
        // The stream's hazard form can have a different ISA alternative
        // with the same spelling, such as Release 6's three-register DIV.
        // Emulated RDHWR is printed in a scoped MIPS32r2 assembler mode.
        if (!enabled(*actual_form) && selected.opcode != Opcode::DataEmulatedRdhwr) {
            const auto& table = *model_registry().instruction_table(subtarget_.target().architecture);
            actual_form = nullptr;
            for (auto index : table.forms.at(opcode)) {
                const auto& alternative = table.entry(index);
                if (!alternative.compressed && enabled(alternative) &&
                    issued_fields_match(word, alternative)) {
                    actual_form = &alternative;
                    break;
                }
            }
        }
        if (!actual_form) {
            diagnostics_.error(selected.location, "MIPS write audit has no effects for '" +
                std::string(opcode) + " " + std::string(operands) + "'");
        } else {
            auto declared = word.effects.writes;
            if (form) for (auto name : form->implicit_writes) {
                // Registry builtins retain these resources on their typed
                // form instead of adding allocator register operands.
                if (const auto id = issued_storage(name); id && id->value >= hi_storage.value)
                    declared.set(id->value);
                if (name == "fcsr") declared.set(fcc0.value);
            }
            auto extra = issued_registers(subtarget_, word, *actual_form).writes & ~declared;
            // The assembler temporary is excluded from allocation.
            extra.reset(1);
            for (unsigned unit = 0; unit < extra.size(); ++unit) {
                if (!extra.test(unit)) continue;
                diagnostics_.error(selected.location, "MIPS emission writes undeclared register " +
                    std::to_string(unit) + " in '" + std::string(opcode) + " " + std::string(operands) + "'");
            }
        }
    }
    if (word.form && word.effects.delayed_result && (opcode == "lwl" || opcode == "lwr") &&
        subtarget_.has_feature(Feature::LoadMergeForwarding)) {
        word.effects.forwardable_merge = true;
        // The memory address still reads the old GPR value if it aliases
        // the merge register.
        if (register_operand(word.field(0), 0) != register_operand(word.field(1), 0))
            word.effects.forwarded_merge_input = word.effects.delayed_result;
    }
    if (form) {
        if (word.form) {
            const auto hazard = [&](std::string_view name) {
                return std::ranges::find(word.form->hazards, name) != word.form->hazards.end();
            };
            if (hazard("coprocessor")) word.effects.events.set(static_cast<unsigned>(HazardEvent::Coprocessor));
            if (!subtarget_.has_feature(Feature::FpuCompareInterlocks)) {
                word.effects.reads_fcc |= hazard("condition-read");
                word.effects.writes_fcc |= hazard("condition-write");
            }
        }
        resolve_form_accesses(word.effects, *form, immediates);
        // Only a VFPU instruction advances its condition pipeline. A
        // control read can be separated from VCMP by a scalar branch.
        if (subtarget_.has_feature(Feature::Vfpu) &&
            std::ranges::any_of(word.effects.resources, [](const HazardAccess& access) {
                return !access.writes && access.resource == "vcc";
            })) {
            const auto& target = subtarget_.target();
            if (const auto* pad = find_instruction(target, "$::_vnop"); pad && pad != form)
                instruction({}, pad->assembly_mnemonic, {}, false,
                            encode_entry(registry_entry(target, *pad), {}, {}), pad);
        }
        const auto implicit = [](const auto& resources, auto& units) {
            for (auto name : resources) {
                if (const auto id = issued_storage(name)) units.set(id->value);
            }
        };
        implicit(form->implicit_reads, word.effects.reads);
        implicit(form->implicit_writes, word.effects.writes);
        if (!subtarget_.has_feature(Feature::HiloInterlocks)) {
            word.effects.reads_hilo |= word.effects.reads.test(hi_storage.value) ||
                word.effects.reads.test(lo_storage.value);
            word.effects.writes_hilo |= word.effects.writes.test(hi_storage.value) ||
                word.effects.writes.test(lo_storage.value);
        }
    } else {
        audit_naked_write(opcode, operands);
    }
    if (opcode == "li" && word.form) {
        const auto text = word.field(word.field_ends.size() - 1);
        std::int64_t value{};
        std::from_chars(text.data(), text.data() + text.size(), value);
        word.width = word_instructions(static_cast<std::uint32_t>(value));
    }
    ++plan_.emitted_instructions;
    append_word(std::move(word));
}

// An instruction without an alternative that the -march CPU lacks.
void FunctionPlanner::diagnose_unavailable(std::string_view opcode) {
    if (!reported_unavailable_.insert(std::string(opcode)).second) return;
    diagnostics_.error(plan_.function_location,
                       "function needs instruction '" +
                           std::string(opcode) + "', which CPU '" +
                           std::string(subtarget_.cpu()) +
                           "' does not have");
}

bool FunctionPlanner::selects_rotate() const {
    return subtarget_.has_feature(Feature::Rotate) &&
           subtarget_.has_instruction(Instruction::Rotrv);
}

bool FunctionPlanner::selects_branch_likely() const {
    using I = Instruction;
    if (!subtarget_.has_feature(Feature::BranchLikely)) return false;
    for (const auto likely : {I::Beql, I::Bnel, I::Beqzl, I::Bnezl,
                              I::Bltzl, I::Bgezl, I::Blezl, I::Bgtzl,
                              I::Bc1tl, I::Bc1fl}) {
        if (!subtarget_.has_instruction(likely)) return false;
    }
    return true;
}

std::string FunctionPlanner::reg_name(std::string_view name) {
    return "$" + std::string(name);
}

std::string FunctionPlanner::memory(std::int64_t offset,
                          std::string_view base) {
    return std::to_string(offset) + "(" + reg_name(base) + ")";
}

void FunctionPlanner::emit_gp_frame_entry(const machine::Function& function) {
    // A distant GOT save includes the selected words of a stack
    // displacement, just like the reload after a call.
    for (const auto& word : function.frame.program->after_prologue)
        issue_target(function, word);
}

std::optional<std::string_view> FunctionPlanner::assigned_fpr(
    const machine::Function& function,
    machine::Register value) const {
    if (value.kind == machine::RegisterKind::Physical && value.id >= fpr_physical_base &&
        value.id < fcc0.value) return fpr_name({value.id});
    if (value.kind != machine::RegisterKind::Virtual ||
        value.id >= function.virtual_register_assignments.size() ||
        !function.virtual_register_assignments[value.id]) {
        return std::nullopt;
    }
    const auto name = fpr_name(
        *function.virtual_register_assignments[value.id]);
    return name.empty() ? std::nullopt
                        : std::optional<std::string_view>{name};
}

std::string_view FunctionPlanner::gpr_operand(const machine::Function& function, machine::Register reg) const {
    if (const auto name = assigned_gpr(function, reg)) return *name;
    diagnostics_.error(function.location, "MIPS instruction requires an allocated GPR");
    return "zero";
}

// Frame programs are described in DWARF register numbers, which are the
// physical register numbers.
native::FrameCfi FunctionPlanner::frame_cfi() const {
    return {29, 0, [](machine::Register reg) { return reg.id; },
            [](unsigned reg) { return std::to_string(reg); }, !options_.unwind_records || debug_frames_};
}

void FunctionPlanner::emit_frame_unwind(const machine::Instruction& word) {
    if (!plan_.cfi) return;
    frame_directives(true, [&](std::ostream& out) {
        for (const auto& record : word.frame_unwind) {
            frame_cfi().emit(out, record);
            frame_cfi().replay(plan_.cfi_state, record);
        }
    });
}

std::string FunctionPlanner::control_operands(const machine::Instruction& word) {
    std::string operands;
    for (const auto& operand : word.operands) {
        if (word.opcode == Opcode::LateJalr && std::holds_alternative<machine::SymbolOperand>(operand))
            continue;
        if (!operands.empty()) operands += ',';
        if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand)) {
            const auto id = machine::PhysicalRegisterId{reg->value.id};
            operands += reg_name(id.value < fpr_physical_base ? gpr_name(id) : fpr_name(id));
        } else if (const auto* imm = std::get_if<machine::ImmediateOperand>(&operand)) {
            operands += std::to_string(static_cast<std::int64_t>(imm->value));
        } else if (const auto* address = std::get_if<machine::FrameAddressOperand>(&operand)) {
            operands += memory(address->offset, gpr_name({address->base.id}));
        } else if (const auto* symbol = std::get_if<machine::SymbolOperand>(&operand)) {
            using enum MipsRelocation;
            const auto name = symbol_expression(*symbol);
            switch (static_cast<MipsRelocation>(symbol->relocation.value)) {
            case GpRelNegHi: operands += "%hi(%neg(%gp_rel(" + name + ")))"; break;
            case GpRelNegLo: operands += "%lo(%neg(%gp_rel(" + name + ")))"; break;
            case Jump26: case Unspecified: operands += name; break;
            default:
                operands += "%" + std::string(mips_relocation_name(symbol->relocation)) +
                            "(" + name + ")";
                break;
            }
            if (word.may_load) {
                operands += "(" + reg_name(gpr_name({word.uses.back().id})) + ")";
                plan_.gp_used = true;
            }
        }
    }
    return operands;
}

void FunctionPlanner::emit_control_word(const machine::Instruction& word, std::string_view mnemonic) {
    const auto operands = control_operands(word);
    const bool absolute = word.opcode == Opcode::LateJalPic0 || word.opcode == Opcode::LateJPic0;
    if (absolute) plan_.directives << ".option pic0\n";
    instruction(word, mnemonic, operands);
    if (absolute) plan_.directives << ".option pic2\n";
    emit_frame_unwind(word);
}

// Prints a frame-program instruction and, unless it fills the delay slot
// of a transfer that leaves the function, the call-frame state after it.
void FunctionPlanner::emit_frame_instruction(const machine::Function& function, const machine::Instruction& value,
                            bool describe) {
    if (!issue_data_words(function, value)) {
        diagnostics_.error(value.location, "MIPS frame operation lacks selected words");
        return;
    }
    if (plan_.cfi && describe) {
        if (plan_.pinned_frame) emit_frame_unwind(value);
        else frame_directives(true, [&](std::ostream& out) {
            frame_cfi().transition(out, plan_.cfi_state, frame_cfi().after(plan_.cfi_state, *value.frame_effect));
        });
    }
}

void FunctionPlanner::emit_frame_entry(const machine::Function& function, const machine::Block& block) {
    const auto first = std::find_if_not(block.instructions.begin(),
                                        block.instructions.end(), phi_instruction);
    for (auto item = first;
         item != block.instructions.end() && is_frame_entry(*item); ++item) {
        emit_frame_instruction(function, *item);
    }
}

// Whether two registers share storage; FR=0 FPR pairs count as one.
bool FunctionPlanner::same_storage(std::uint32_t left, std::uint32_t right) const {
    if (left >= fpr_physical_base && right >= fpr_physical_base &&
        !subtarget_.has_feature(Feature::Fp64)) {
        return (left - fpr_physical_base) / 2 == (right - fpr_physical_base) / 2;
    }
    return left == right;
}

// A frame-program function describes each block with the entry state
// or, once its prologue has run, the body state.
void FunctionPlanner::cfi_enter_block(const machine::Function& function, machine::BlockId id) {
    if (!plan_.cfi || !function.frame.program) return;
    // Entry setup and the ordinary entry block share a CFA state.
    if (!function.frame.prologue_block && id == function.entry) return;
    if (!plan_.framed[id.value] || function.frame.begins_at(id)) {
        frame_directives(false, [&](std::ostream& out) {
            frame_cfi().transition(out, plan_.cfi_state, frame_cfi().entry());
        });
        return;
    }
    // The body's state with the separately wrapped registers saved on
    // the way here.
    auto state = plan_.cfi_body;
    if (id.value < plan_.component_entry_saves.size()) {
        for (const auto& save : plan_.component_entry_saves[id.value]) {
            state = frame_cfi().after(state, save);
        }
    }
    frame_directives(false, [&](std::ostream& out) { frame_cfi().transition(out, plan_.cfi_state, state); });
}

std::string_view FunctionPlanner::control_mnemonic(Opcode opcode) {
    switch (opcode) {
#define CONTROL(name, spelling, mnemonic) case Opcode::name: return mnemonic;
#include "target/mips/control_opcodes.def"
#undef CONTROL
    default: return {};
    }
}

// BC1T or BC1F on the condition of floating_compare: BC1NEZ or BC1EQZ
// on release6_condition_fpr on Release 6, which has no branch-likely
// forms.
void FunctionPlanner::floating_branch(const machine::Instruction& word, bool on_condition, std::string_view target,
                     bool likely, std::string_view condition) {
    if (!release6(subtarget_)) {
        instruction(word, std::string(on_condition ? "bc1t" : "bc1f") + (likely ? "l" : ""),
                    target);
        return;
    }
    instruction(word, on_condition ? "bc1nez" : "bc1eqz",
                reg_name(condition.empty() ? release6_condition_fpr(subtarget_) : condition) + "," +
                    std::string(target));
}

// The branch forms are already bundled in the block's transfer plan.
void FunctionPlanner::condition_value(const machine::Function& function, const ConditionMaterialization& plan) {
    if (plan.before) issue_target(function, *plan.before);
    const auto& target = std::get<machine::SymbolOperand>(plan.branch->operands.front());
    floating_branch(*plan.branch, plan.branch->opcode == Opcode::BranchFloatTrue, target.name, plan.likely);
    issue_target(function, *plan.branch->delay_slot);
    if (plan.after) issue_target(function, *plan.after);
    emit_local_word(function, plan.label);
}

// A planned delay-slot instruction: one move or one target operation,
// with its own source position.
void FunctionPlanner::emit_delay_slot(const machine::Function& function,
                     const machine::Instruction& value,
                     const machine::Instruction* call) {
    // A debugger looks up the caller at the return PC minus one,
    // inside the delay slot. Attribute that address to the call site.
    const auto& origin = call ? *call : value;
    const auto location = std::exchange(plan_.pending_location, origin.location);
    const auto site = std::exchange(plan_.pending_site, origin.inline_site);
    if (value.kind == machine::InstructionKind::Copy) {
        emit_copy(function, value);
    } else {
        issue_target(function, value);
    }
    plan_.pending_location = location;
    plan_.pending_site = site;
}

void FunctionPlanner::emit_successor_delay_instruction(
    const machine::Function& function, const machine::Instruction& value) {
    if (value.frame_effect) emit_frame_instruction(function, value, false);
    else if (value.kind == machine::InstructionKind::Copy) emit_copy(function, value);
    else issue_target(function, value);
    if (auto* word = std::get_if<IssuedInstruction>(&plan_.hazards.records().back())) word->of_target = true;
    // The target retains its transfer and the padding after its resume
    // label. The textual fallthrough of an unconditional or annulled
    // edge does not execute the copied transfer.
    if (successor_zero_transfer(function, value))
        plan_.hazards.resume_delayed_result();
}

void FunctionPlanner::emit_copy(const machine::Function& function, const machine::Instruction& value) {
    if (!issue_data_words(function, value))
        diagnostics_.error(value.location, "MIPS copy lacks selected data words");
}

// -g: where the variables are before each instruction, from the
// registers allocation assigned and the homes of the values without one.
void FunctionPlanner::prepare_variable_locations(const machine::Function& function) {
    plan_.locations.reset();
    plan_.deferred_locations.clear();
    if (!debug_ || !debug_->variables() || function.debug_states.empty() ||
        hir_.function(function.source).naked)
        return;
    // Homes are given from the CFA where it is exact, and otherwise from
    // the frame register, which a shrink-wrapped frame moves.
    const auto base = plan_.local_frame_base;
    std::vector<std::optional<native::DebugLocation>> homes(function.virtual_registers.size());
    native::VariableLocations::Target target;
    target.spill_location = [&function, base](machine::StackSlotId id) -> std::optional<native::DebugLocation> {
        const auto& slot = function.stack_slots[id.value];
        if (!slot.frame_offset || slot.elided) return {};
        native::DebugLocation location{native::DebugLocation::Kind::Memory, base, *slot.frame_offset};
        location.storage_bytes = slot.size;
        return location;
    };
    if ((plan_.cfi && !plan_.realignment) || !function.frame.prologue_block) {
        for (const auto& slot : function.stack_slots) {
            if (!slot.spill_for || slot.spill_for->value >= homes.size() || slot.elided ||
                !slot.frame_offset)
                continue;
            homes[slot.spill_for->value] = target.spill_location(slot.id);
        }
    }
    // A value kept in either register bank can have an explicit call-save
    // cell. Keep following the cell when a reload starts a new SSA range.
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto value : instruction.live_across_call) {
                if (value.id >= homes.size() || !homes[value.id]) continue;
                if (target.saved_slots.empty()) target.saved_slots.resize(homes.size());
                target.saved_slots[value.id] = spill_slot(function, value)->id;
            }
        }
    }
    target.is_phi = phi_instruction;
    target.reg = [&function](machine::Register value) -> std::optional<unsigned> {
        if (value.kind == machine::RegisterKind::Physical) {
            if (value.id < fpr_physical_base + 32) return value.id;
            return std::nullopt;
        }
        if (const auto storage = machine::storage_register(function, value.id)) return storage->value;
        return std::nullopt;
    };
    for (std::uint32_t id = 0; id < homes.size(); ++id) {
        if (machine::home_register(function, id) &&
            (target.saved_slots.empty() || !target.saved_slots[id])) homes[id].reset();
    }
    target.home = [homes = std::move(homes)](machine::Register value)
        -> std::optional<native::DebugLocation> {
        if (value.kind != machine::RegisterKind::Virtual || value.id >= homes.size())
            return std::nullopt;
        return homes[value.id];
    };
    target.splits = [](const machine::Instruction& call) { return call.live_across_call; };
    plan_.locations.emplace(function, std::move(target));
}

native::VariableLocations::State FunctionPlanner::common_locations(
    const native::VariableLocations::State& left,
    const native::VariableLocations::State& right) {
    native::VariableLocations::State result;
    std::set_intersection(left.begin(), left.end(), right.begin(), right.end(),
                          std::back_inserter(result),
                          [](const auto& a, const auto& b) {
                              return a.first != b.first ? a.first < b.first
                                   : std::tie(a.second.kind, a.second.reg, a.second.offset,
                                              a.second.is_signed) <
                                         std::tie(b.second.kind, b.second.reg, b.second.offset,
                                                  b.second.is_signed);
                          });
    return result;
}

// The locations follow allocated instruction order. A moved write makes
// its destination unavailable between its original and issued positions.
// For a delayed instruction the old value can still be elsewhere.
void FunctionPlanner::show_locations(const machine::Function& function, native::VariableLocations::State state,
                    machine::BlockId block, std::size_t index,
                    std::optional<native::VariableLocations::State> writing) {
    defer_locations(function, state, block, index);
    if (writing) defer_locations(function, *writing, block, index);
    variable_locations(std::move(state), std::move(writing));
}

void FunctionPlanner::variable_locations(IssuedDebug::State state,
                                         std::optional<IssuedDebug::State> writing) {
    if (!plan_.issued_debug) {
        debug_->variable_locations(plan_.directives, state, writing ? &*writing : nullptr);
        return;
    }
    plan_.issued_debug->locations(std::move(state), std::move(writing));
}

void FunctionPlanner::defer_locations(const machine::Function& function, native::VariableLocations::State& state,
                     machine::BlockId block, std::size_t index) {
    using Kind = native::DebugLocation::Kind;
    const auto overwritten = [](const auto& writes, const native::DebugLocation& location) {
        return std::any_of(writes.begin(), writes.end(), [&](const auto& write) {
            if (location.kind == Kind::Memory && write.kind == Kind::Memory)
                return write.reg == location.reg && write.offset == location.offset;
            return write == location;
        });
    };
    for (const auto& deferred : plan_.deferred_locations) {
        const auto stale = [&](const native::DebugLocation& location) {
            return location.kind != Kind::Constant && overwritten(deferred.written, location);
        };
        std::erase_if(state, [&](const auto& entry) { return stale(entry.second); });
        // A fallthrough donor has already executed in the preceding slot.
        if (deferred.source_block == block.value && index <= deferred.source) continue;
        // What the instructions between the deferred one and this one
        // write.
        std::vector<native::DebugLocation> between;
        const auto collect = [&](machine::BlockId owner, std::size_t first, std::size_t last) {
            const auto* source = find_block(function, owner);
            for (auto at = first; source && at < last && at < source->instructions.size(); ++at) {
                const auto written = plan_.locations->written(source->instructions[at]);
                between.insert(between.end(), written.begin(), written.end());
            }
        };
        if (deferred.source_block == block.value) {
            collect(block, deferred.source + 1, index);
        } else {
            collect({deferred.source_block}, deferred.source + 1, std::numeric_limits<std::size_t>::max());
            collect(block, 0, index);
        }
        const auto* earlier = plan_.locations->bindings({deferred.source_block}, deferred.source);
        const auto* now = plan_.locations->bindings(block, index);
        const auto bound = [](const std::vector<machine::DebugValue>* values, std::uint32_t variable)
            -> const machine::DebugValue* {
            if (!values) return nullptr;
            const auto found = std::find_if(values->begin(), values->end(),
                [&](const machine::DebugValue& value) { return value.variable == variable; });
            return found == values->end() ? nullptr : &*found;
        };
        const auto same_binding = [&](std::uint32_t variable) {
            const auto* was = bound(earlier, variable);
            const auto* is = bound(now, variable);
            return was && is && was->value == is->value && was->constant == is->constant;
        };
        // The delayed operation still has its original source position.
        // At the transfer and its slot only show values common to both.
        const auto* owner = find_block(function, block);
        if (deferred.block == block.value && deferred.consumer == index &&
            owner->instructions[index].kind != machine::InstructionKind::Call) {
            std::erase_if(state, [&](const auto& entry) { return !same_binding(entry.first); });
        }
        // Its own state says where a local in memory is current.
        for (const auto& entry : plan_.locations->before({deferred.source_block}, deferred.source)) {
            if (entry.second.kind == Kind::LocalSlot || !same_binding(entry.first) || stale(entry.second) ||
                overwritten(between, entry.second) ||
                std::any_of(state.begin(), state.end(),
                            [&](const auto& held) { return held.first == entry.first; }))
                continue;
            state.insert(std::lower_bound(state.begin(), state.end(), entry,
                                          [](const auto& a, const auto& b) { return a.first < b.first; }),
                         entry);
        }
    }
}

void FunctionPlanner::emit_selected_call(const machine::Function& function, const machine::Instruction& call,
                        std::span<const machine::Instruction> code) {
    if (!call.tail_transfer && plan_.locations) {
        show_locations(function, plan_.locations->during_call({plan_.emitting_block}, plan_.emitting_index),
                       {plan_.emitting_block}, plan_.emitting_index);
    }
    const auto remembered = plan_.cfi_state;
    bool remembers = false;
    for (const auto& word : code) {
        const auto opcode = decode_opcode(word.opcode);
        if (opcode == Opcode::LateLabel) {
            code_label(std::get<machine::SymbolOperand>(word.operands.front()).name);
            continue;
        }
        const bool transfer = selected_call_transfer(opcode);
        if (call.tail_transfer && !remembers && (word.frame_effect || transfer)) {
            if (plan_.cfi && (!plan_.records || debug_frames_) && !scheduled_debug_cfi())
                plan_.directives << ".cfi_remember_state\n";
            if (plan_.locations) variable_locations({});
            remembers = true;
        }
        if (debug_ && transfer && call.tail_transfer) debug_boundary([this, id = call.debug_call](std::ostream& out) {
            debug_->call_site(out, id, true);
        });
        if (transfer && plan_.probe_map) plan_.probe_call = &call;
        issue_target(function, word);
        plan_.probe_call = nullptr;
        if (!transfer) continue;
        if (call.direct_callee) plan_.hazards.direct_call(*call.direct_callee);

        const auto& slot = *word.delay_slot;
        if (slot.frame_effect) {
            emit_frame_instruction(function, slot, !call.tail_transfer);
        } else if (word.delay_slot == call.delay_slot || slot.kind == machine::InstructionKind::Copy) {
            emit_delay_slot(function, slot, &call);
        } else {
            issue_target(function, slot);
        }
        if (debug_ && !call.tail_transfer) {
            native::DebugInfo::LocationState surviving;
            if (plan_.locations) {
                surviving = plan_.locations->during_call({plan_.emitting_block}, plan_.emitting_index);
                // The slot executes before the callee sees its arguments.
                const auto writes = plan_.locations->written(slot);
                std::erase_if(surviving, [&](const auto& item) {
                    return std::ranges::find(writes, item.second) != writes.end();
                });
            }
            debug_boundary([this, id = call.debug_call, surviving = std::move(surviving)](std::ostream& out) {
                debug_->call_site(out, id, false, surviving);
            });
        }
    }
    if (remembers && plan_.cfi) {
        // A fill can advance a frame effect across the original remember
        // point. Restore the known incoming rules at the continuation.
        if (scheduled_debug_cfi()) {
            frame_directives(false, [&](std::ostream& out) { frame_cfi().transition(out, plan_.cfi_state, remembered); });
        } else {
            if (!plan_.records || debug_frames_) plan_.directives << ".cfi_restore_state\n";
            plan_.cfi_state = remembered;
        }
    }
}

bool FunctionPlanner::emit_phi_edge_copies(
    const machine::Function& function, const BlockTransfers& layout,
    machine::BlockId predecessor, machine::BlockId successor, bool emit_transfer) {
    const auto found = layout.phi_edges.find(edge_key(predecessor, successor));
    if (found == layout.phi_edges.end()) return false;
    const auto& program = found->second;
    if (!program.transfer || !emit_transfer) return false;
    const auto& transfer = *program.transfer;
    issue_target(function, transfer);
    if (program.forwarded) emit_delay_slot(function, *transfer.delay_slot);
    else issue_target(function, *transfer.delay_slot);
    return true;
}

void FunctionPlanner::issue_target(const machine::Function& function,
                                  const machine::Instruction& value,
                                  const ConditionMaterialization* materialization) {
    if (value.frame_effect) {
        emit_frame_instruction(function, value);
        return;
    }
    const auto control = control_mnemonic(decode_opcode(value.opcode));
    if (!control.empty()) {
        emit_control_word(value, control);
        return;
    }
    if (value.defs.size() == 1 && formed_value(function, value.defs.front())) return;
    const auto opcode = decode_opcode(value.opcode);
    const auto physical_storage = [&](machine::Register reg) {
        return reg.kind == machine::RegisterKind::Physical ? machine::PhysicalRegisterId{reg.id}
                                                           : *machine::storage_register(function, reg.id);
    };
    if (opcode >= Opcode::MemoryLb && opcode <= Opcode::MemoryOr) {
        const auto name = opcode_name(value.opcode).substr(std::string_view("mips.word.").size());
        const auto gpr = [&](machine::Register r) { return reg_name(gpr_name(physical_storage(r))); };
        if (opcode == Opcode::MemoryOr) {
            instruction(value, name, gpr(value.defs.front()) + "," + gpr(value.uses[0]) + "," + gpr(value.uses[1]));
        } else {
            const auto imm = static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(value.operands.front()).value);
            if (opcode == Opcode::MemorySrl) {
                instruction(value, name, gpr(value.defs.front()) + "," + gpr(value.uses[0]) + "," + std::to_string(imm));
            } else {
                const auto data = value.may_load ? value.defs.front() : value.uses[1];
                instruction(value, name, gpr(data) + "," + memory(imm, gpr_name(physical_storage(value.uses.front()))));
            }
        }
        return;
    }
    if (issue_data_words(function, value)) return;
    if (materialization) {
        issue_target(function, materialization->compare);
        condition_value(function, *materialization);
        return;
    }
    if (opcode == Opcode::ImmediateOne) {
        instruction(value, "li", reg_name(gpr_name({value.defs.front().id})) + ",1");
        return;
    }
    if (opcode == Opcode::Sync) {
        instruction(value, "sync");
        return;
    }
    if (opcode == Opcode::StoreAtomicAdd) {
        const auto source = value.uses.at(1);
        instruction(value, source.mode.bits > 32 ? "saad" : "saa",
                    reg_name(gpr_operand(function, source)) +
                    ",(" + reg_name(gpr_operand(function, value.uses.front())) + ")");
        return;
    }
    if (opcode == Opcode::Ll || opcode == Opcode::Sc) {
        const auto data = value.defs.front();
        const bool wide = data.mode.bits > 32;
        instruction(value, opcode == Opcode::Ll ? (wide ? "lld" : "ll") : (wide ? "scd" : "sc"),
                    reg_name(gpr_operand(function, data)) + ",0(" +
                    reg_name(gpr_operand(function, value.uses.front())) + ")");
        return;
    }
    if (opcode == Opcode::MoveGpr || opcode == Opcode::MovS || opcode == Opcode::MovD) {
        const auto dst = physical_storage(value.defs.front());
        const auto src = physical_storage(value.uses.front());
        const bool integer = opcode == Opcode::MoveGpr;
        instruction(value, integer ? "move" : opcode == Opcode::MovS ? "mov.s" : "mov.d",
                    reg_name(integer ? gpr_name(dst) : fpr_name(dst)) + "," +
                    reg_name(integer ? gpr_name(src) : fpr_name(src)));
        return;
    }
    if (opcode >= Opcode::Lui && opcode <= Opcode::Sltiu) {
        const auto out = assigned_gpr(function, value.defs.front());
        auto mnemonic = integer_word_mnemonic(opcode);
        std::string operands = reg_name(*out);
        for (const auto use : value.uses) operands += "," + reg_name(*assigned_gpr(function, use));
        if (!value.operands.empty()) {
            const auto& imm = std::get<machine::ImmediateOperand>(value.operands.front());
            operands += "," + std::to_string(static_cast<std::int64_t>(imm.value));
        }
        instruction(value, mnemonic, operands);
        return;
    }
    if (opcode == Opcode::UnalignedLoadSigned || opcode == Opcode::UnalignedLoadUnsigned ||
        opcode == Opcode::UnalignedStore) {
        diagnostics_.error(value.location, "unaligned MIPS access needs selected memory words");
        return;
    }
    if (opcode == Opcode::Nop) {
        instruction(value, "nop");
        return;
    }
    if (opcode == Opcode::Phi || opcode == Opcode::LifetimeStart ||
        opcode == Opcode::LifetimeEnd || opcode == Opcode::IntrinsicNoop) {
        return;
    }
    if (opcode == Opcode::Machine) {
        emit_machine_form(function, value);
        return;
    }
    if (opcode == Opcode::Parameter || opcode == Opcode::Fparameter) {
        diagnostics_.error(value.location, "unselected MIPS parameter reached assembly emission");
        return;
    }

    if (opcode == Opcode::Invalid) {
        diagnostics_.error(value.location,
                           "unsupported operation reached the MIPS assembly emitter");
        return;
    }
    diagnostics_.error(value.location,
                       "unknown MIPS target opcode in assembly emission");
}

void FunctionPlanner::emit_condition_transfer(const machine::Function& function,
    const machine::Instruction& word, const std::string& destination, bool likely) {
    const auto test = decode_opcode(word.condition_predicate);
    if (test == Opcode::Machine) {
        auto encoded = word;
        encoded.operands.erase(encoded.operands.begin());
        emit_machine_form(function, encoded, destination);
    } else if (test == Opcode::BranchFloatTrue || test == Opcode::BranchFloatFalse) {
        floating_branch(word, test == Opcode::BranchFloatTrue, destination, likely,
                        fpr_name({word.uses.front().id}));
    } else {
        auto mnemonic = std::string(opcode_name(word.condition_predicate).substr(5));
        std::string inputs;
        for (const auto use : word.uses) inputs += reg_name(gpr_operand(function, use)) + ",";
        if (likely) mnemonic += 'l';
        instruction(word, mnemonic, inputs + destination);
    }
}

void FunctionPlanner::emit_local_word(const machine::Function& function,
                                       const machine::Instruction& word) {
    using enum Opcode;
    const auto opcode = decode_opcode(word.opcode);
    if (opcode == LateLabel) {
        code_label(std::get<machine::SymbolOperand>(word.operands.front()).name);
        return;
    }
    if (opcode == LateAlign) {
        plan_.hazards.layout_directive({1U << std::get<machine::ImmediateOperand>(word.operands.front()).value});
        plan_.directives << ".p2align " << std::get<machine::ImmediateOperand>(word.operands.front()).value << '\n';
        return;
    }
    if (opcode >= LateData8 && opcode <= LateData64) {
        plan_.hazards.layout_directive({1, 1U << (static_cast<unsigned>(opcode) - static_cast<unsigned>(LateData8))});
        static constexpr std::array<std::string_view, 4> directives{".byte", ".short", ".word", ".dword"};
        plan_.directives << '\t' << directives[static_cast<unsigned>(opcode) - static_cast<unsigned>(LateData8)]
                << ' ' << std::get<machine::ImmediateOperand>(word.operands.front()).value << '\n';
        return;
    }
    if (word.kind == machine::InstructionKind::ConditionalBranch) {
        const auto& target = std::get<machine::SymbolOperand>(word.operands.front());
        emit_condition_transfer(function, word, target.name, false);
    } else if (word.kind == machine::InstructionKind::Copy) {
        emit_copy(function, word);
    } else {
        issue_target(function, word);
    }
    if (!word.delay_slot) return;
    if (word.opcode == Opcode::Machine) emit_delay_slot(function, *word.delay_slot);
    else issue_target(function, *word.delay_slot);
}

void FunctionPlanner::emit_edge_jump(
    const machine::Function& function, const EdgeJump& jump) {
    issue_target(function, jump.transfer);
    const auto& slot = *jump.transfer.delay_slot;
    if (jump.successor_slot) {
        const auto location = std::exchange(plan_.pending_location, slot.location);
        const auto site = std::exchange(plan_.pending_site, slot.inline_site);
        if (jump.probe_successor && plan_.probe_map &&
            !plan_.probe_uncovered[jump.probe_successor->value])
            plan_.edge_probes = function.blocks[jump.probe_successor->value].probes;
        emit_successor_delay_instruction(function, slot);
        plan_.edge_probes = {};
        plan_.pending_location = location;
        plan_.pending_site = site;
    } else {
        issue_target(function, slot);
    }
}

void FunctionPlanner::emit_terminator(
    const machine::Function& function,
    const BlockTransfers& layout,
    const machine::Instruction& value,
    machine::BlockId predecessor,
    ExitSlot slot,
    std::string_view resume_after_compare) {
    const auto& planned_block = layout.block(predecessor);
    const auto* delay = slot.occupant;
    const auto emit_delay = [&] {
        if (delay) emit_delay_slot(function, *delay);
        else instruction({}, "nop");
    };
    if (value.kind == machine::InstructionKind::Return) {
        switch (planned_block.return_route) {
        case ReturnRoute::InlineFrame:
            emit_frame_exit(function, *planned_block.epilogue);
            break;
        case ReturnRoute::Direct:
            if (!abi_model(function.abi)->interrupt.empty()) {
                if (const auto& restore = planned_block.exit_word->delay_slot)
                    emit_frame_instruction(function, *restore, false);
                else if (delay) emit_delay_slot(function, *delay);
                interrupt_frame(function, true);
                break;
            }
            [[fallthrough]];
        case ReturnRoute::SharedJump:
            issue_target(function, *planned_block.exit_word);
            if (const auto& restore = planned_block.exit_word->delay_slot)
                emit_frame_instruction(function, *restore, false);
            else emit_delay();
            break;
        case ReturnRoute::SharedFallthrough:
            break;
        }
        return;
    }
    if (value.kind == machine::InstructionKind::Branch) {
        const auto successor =
            std::get<machine::BlockOperand>(value.operands.front()).target;
        if (planned_block.returns_on_edge) {
            const auto* copy = planned_block.edge_result;
            if (copy || planned_block.return_edge_copies) {
                if (delay) emit_delay_slot(function, *delay);
            }
            if (plan_.probe_map && !plan_.probe_uncovered[successor.value])
                plan_.probe_map->block(plan_.directives, function.blocks[successor.value].probes);
            if (copy) {
                emit_phi_edge_copies(function, layout, predecessor, successor);
                issue_target(function, *planned_block.exit_word);
                emit_copy(function, *copy);
            } else if (planned_block.return_edge_copies) {
                emit_phi_edge_copies(function, layout, predecessor, successor, true);
            } else {
                issue_target(function, *planned_block.exit_word);
                if (delay) emit_delay_slot(function, *delay);
                else instruction({}, "nop");
            }
            return;
        }
        if (emit_phi_edge_copies(function, layout, predecessor, successor, true)) return;
        if (planned_block.edge_jump) {
            if (delay) {
                issue_target(function, planned_block.edge_jump->ordinary);
                emit_delay_slot(function, *delay);
            } else {
                emit_edge_jump(function, *planned_block.edge_jump);
            }
        } else if (delay) {
            emit_delay_slot(function, *delay);
        }
        return;
    }
    if (value.kind == machine::InstructionKind::ConditionalBranch) {
        const auto* phi = planned_block.branch_slot == BranchSlot::Phi
            ? value.delay_slot.get() : (planned_block.inspect_likely_phi || !delay)
            ? planned_block.phi_slot.get() : nullptr;
        const auto& selected = phi ? *planned_block.phi_branch : *planned_block.primary;
        const auto& destination = std::get<machine::SymbolOperand>(selected.word.operands.front()).name;
        if (!resume_after_compare.empty()) code_label(resume_after_compare);
        emit_condition_transfer(function, selected.word, destination, selected.likely);
        if (phi) {
            emit_delay_slot(function, *phi);
            return;
        }
        if (selected.word.condition_predicate == Opcode::Machine) {
            // A delayed form has an empty slot. A compact form needs
            // an ordinary word before a following control transfer.
            instruction({}, "nop");
        } else if (selected.successor_slot) {
            if (selected.probe_successor && plan_.probe_map &&
                !plan_.probe_uncovered[selected.probe_successor->value])
                plan_.edge_probes = function.blocks[selected.probe_successor->value].probes;
            emit_successor_delay_instruction(function, *value.delay_slot);
            plan_.edge_probes = {};
        } else {
            emit_delay();
        }
        if (planned_block.edge_jump) emit_edge_jump(function, *planned_block.edge_jump);
        else if (selected.after_slot)
            emit_phi_edge_copies(function, layout, predecessor, *selected.after_slot, true);
        if (selected.copy_stub) {
            code_label(destination);
            emit_phi_edge_copies(function, layout, predecessor, *selected.copy_stub, true);
        }
        return;
    }
    if (value.kind == machine::InstructionKind::IndirectBranch) {
        issue_target(function, *planned_block.exit_word);
        for (const auto& operand : value.operands) {
            if (const auto* block = std::get_if<machine::BlockOperand>(&operand))
                plan_.hazards.add_indirect_target(block_label(function, block->target));
        }
        emit_delay();
        return;
    }
    if (value.kind == machine::InstructionKind::Trap) {
        instruction({}, "break", "7");
        return;
    }
    // `unreachable` deliberately emits no hidden trap: reaching it is outside
    // the source contract, whereas the explicit trap intrinsic uses BREAK.
}

void FunctionPlanner::interrupt_frame(const machine::Function& function, bool load) {
    const auto& abi = *abi_model(function.abi);
    const bool wide = subtarget_.has_feature(Feature::Mips3);
    const bool fp = subtarget_.has_feature(Feature::HardFloat) &&
        std::ranges::any_of(function.callee_saved_registers, [](auto r) {
            return r.value >= fpr_physical_base && r.value < fcc0.value;
        });
    const bool frame = fp || function.frame.program->stack_size || abi.save_exception_state;
    const auto reg = [&](unsigned id) {
        return machine::Register::physical_register({id}, wide ? machine::i64 : machine::i32);
    };
    const auto k0 = reg(26), k1 = reg(27), sp = reg(29), at = reg(1);
    // Large frame adjustments and far save addresses expand through AT
    // before ordinary saves and after ordinary restores.
    const bool far = function.frame.program->stack_size > 32767;
    const auto word = [&](std::string_view op, std::string args, std::vector<machine::Register> defs,
                          std::vector<machine::Register> uses) {
        machine::Instruction inst;
        inst.location = function.location;
        inst.defs = std::move(defs);
        inst.uses = std::move(uses);
        if (op == "ctc1") inst.clobbers.push_back(machine::Register::physical_register(fcc0, machine::i32));
        instruction(inst, op, args);
    };
    if (!load && plan_.cfi) frame_directives(false, [](auto& out) { out << ".cfi_signal_frame\n"; });
    if (frame) {
        if (!load) {
            word("or", "$k0,$sp,$zero", {k0}, {sp});
            word(wide ? "daddiu" : "addiu", "$k1,$zero,-16", {k1}, {});
            word("and", "$sp,$sp,$k1", {sp}, {sp, k1});
            word(wide ? "daddiu" : "addiu", far ? "$sp,$sp,-48" : "$sp,$sp,-32", {sp}, {sp});
            if (far) word(wide ? "sd" : "sw", "$at,32($sp)", {}, {at, sp});
            word(wide ? "sd" : "sw", "$k0,0($sp)", {}, {k0, sp});
            if (plan_.cfi) frame_directives(false, [](auto& out) { out << ".cfi_offset 29, 0\n"; });
        }
        const auto system = [&](std::string_view read, std::string_view write, const std::string& field,
                                unsigned offset, bool full) {
            const auto mem = "$k0," + std::to_string(offset) + "($sp)";
            if (load) {
                word(full ? "ld" : "lw", mem, {k0}, {sp});
                word(write, "$k0," + field, {}, {k0});
            } else {
                word(read, "$k0," + field, {k0}, {});
                word(full ? "sd" : "sw", mem, {}, {k0, sp});
            }
        };
        if (fp) system("cfc1", "ctc1", "$31", 24, false);
        if (abi.save_exception_state) {
            // Restore Status (including EXL) before publishing EPC.
            system("mfc0", "mtc0", "$12", 16, false);
            system(wide ? "dmfc0" : "mfc0", wide ? "dmtc0" : "mtc0", "$14", 8, wide);
        }
        if (load) {
            if (far) word(wide ? "ld" : "lw", "$at,32($sp)", {at}, {sp});
            word(wide ? "ld" : "lw", "$sp,0($sp)", {sp}, {sp});
            if (plan_.cfi) frame_directives(false, [](auto& out) { out << ".cfi_restore 29\n"; });
            if (abi.save_exception_state)
                for (unsigned i = 0; i < 3; ++i) instruction({}, "nop");
        }
    }
    if (!load) return;
    if (abi.interrupt_return == InterruptReturn::Rfe) {
        word("mfc0", "$k0,$14", {k0}, {});
        word("jr", "$k0", {}, {k0});
        instruction({}, "rfe");
    } else instruction({}, "eret");
}

void FunctionPlanner::emit_frame_exit(const machine::Function& function, const FrameExit& epilogue) {
    auto restores = epilogue.restores;
    if (epilogue.first_restore) {
        // All paths reaching the resume label have done the load. Its
        // CFI change belongs here, never at a jump's textual successor.
        if (!epilogue.elide_first) emit_frame_instruction(function, restores.front());
        else if (plan_.cfi) frame_directives(false, [&](std::ostream& out) {
            const auto& effect = *restores.front().frame_effect;
            frame_cfi().transition(out, plan_.cfi_state, frame_cfi().after(plan_.cfi_state, effect));
        });
        code_label(epilogue.resume_name);
        restores = restores.subspan(1);
    }
    for (const auto& restore : restores) emit_frame_instruction(function, restore);
    const bool hardware = !abi_model(function.abi)->interrupt.empty();
    if (!hardware) issue_target(function, epilogue.transfer);
    const auto& slot = *epilogue.transfer.delay_slot;
    if (slot.frame_effect) emit_frame_instruction(function, slot, false);
    else if (!hardware || slot.opcode != Opcode::Nop) issue_target(function, slot);
    if (hardware) interrupt_frame(function, true);
}

void FunctionPlanner::select_compact_transfers() {
    auto code = plan_.hazards.take_code();
    const auto& function = *plan_.issued_function;
    const auto& entity = hir_.function(function.source);
    const auto self = assembly_symbol(function.symbol);
    std::optional<bool> nearby_self;
    const auto local_self_transfer = [&](const IssuedInstruction& word) {
        if (pic_ != PicModel::None || entity.weak || word.targets.empty() ||
            word.targets.front() != self ||
            (entity.linkage == Linkage::Global && entity.visibility == hir::SymbolVisibility::Default))
            return false;
        if (!nearby_self) {
            // Keep the JUMP26 contract for calls whose relative reach the
            // compiler cannot prove. Allow room for later branch expansion.
            std::uint64_t bytes = 0;
            for (const auto& item : code) {
                if (const auto* directive = std::get_if<LayoutDirective>(&item)) {
                    if (directive->new_part) {
                        nearby_self = false;
                        return false;
                    }
                    bytes += static_cast<std::uint64_t>(directive->alignment) - 1 + directive->bytes;
                } else if (const auto* instruction = std::get_if<IssuedInstruction>(&item)) {
                    bytes += 4ULL * instruction->width;
                }
            }
            nearby_self = bytes < (1U << 20);
        }
        return *nearby_self;
    };
    std::vector<PlannedCode> selected;
    selected.reserve(code.size());
    const auto gpr = [](std::string_view field) {
        return field.starts_with('$') ? gpr_id(field.substr(1)) : std::nullopt;
    };
    const auto pair = [](std::string_view a, std::string_view b) {
        return std::string(a) + ',' + std::string(b);
    };
    for (std::size_t i = 0; i < code.size(); ++i) {
        auto* word = std::get_if<IssuedInstruction>(&code[i]);
        const auto* slot = i + 1 < code.size() ? std::get_if<IssuedInstruction>(&code[i + 1]) : nullptr;
        if (!word || !word->form || !word->form->delay_slot || word->form->likely ||
            word->encoding || !slot || !slot->nop() || !slot->effects.resources.empty()) {
            selected.push_back(std::move(code[i]));
            continue;
        }

        const auto op = word->mnemonic;
        std::string_view mnemonic;
        std::string operands;
        bool remove_compare = false;
        bool forbidden_slot = false;
        if (op == "b" || op == "bal" || ((op == "j" || op == "jal") && local_self_transfer(*word))) {
            mnemonic = op == "b" || op == "j" ? "bc" : "balc";
            operands = word->operands;
        } else if (op == "jr" || (op == "jalr" && word->field_ends.size() == 1)) {
            mnemonic = op == "jalr" ? "jialc" : word->field(0) == "$ra" ? "jrc" : "jic";
            operands = mnemonic == "jrc" ? word->operands : pair(word->field(0), "0");
        } else if (word->flow == WordFlow::Conditional && !word->targets.empty()) {
            forbidden_slot = true;
            const auto& target = word->targets.front();
            if (op == "beq" || op == "bne" || op == "beqz" || op == "bnez") {
                auto a = word->field(0);
                auto b = word->field_ends.size() == 3 ? word->field(1) : std::string_view("$zero");
                const bool equal = op == "beq" || op == "beqz";
                const auto lhs = gpr(a), rhs = gpr(b);
                if (lhs && rhs && lhs != rhs) {
                    if (lhs->value > rhs->value) std::swap(a, b);
                    if (a == "$zero") {
                        mnemonic = equal ? "beqzc" : "bnezc";
                        operands = pair(b, target);
                        // The allocator uses $at as an ephemeral result for
                        // a fused ordering test with two register inputs.
                        const auto* compare = selected.empty() ? nullptr :
                            std::get_if<IssuedInstruction>(&selected.back());
                        if (b == "$at" && compare && compare->block == word->block &&
                            (compare->mnemonic == "slt" || compare->mnemonic == "sltu") &&
                            !compare->encoding && compare->field(0) == "$at" &&
                            compare->effects.resources.empty()) {
                            const auto left = gpr(compare->field(1)), right = gpr(compare->field(2));
                            const auto* previous = selected.size() < 2 ? nullptr :
                                std::get_if<IssuedInstruction>(&selected[selected.size() - 2]);
                            if (left && right && left->value > 1 && right->value > 1 &&
                                left != right && (!previous || previous->flow == WordFlow::Next)) {
                                remove_compare = true;
                                mnemonic = compare->mnemonic == "slt"
                                    ? (equal ? "bgec" : "bltc") : (equal ? "bgeuc" : "bltuc");
                                operands = pair(pair(compare->field(1), compare->field(2)), target);
                            }
                        }
                    } else {
                        mnemonic = equal ? "beqc" : "bnec";
                        operands = pair(pair(a, b), target);
                    }
                }
            } else {
                if (op == "bltz") mnemonic = "bltzc";
                if (op == "bgez") mnemonic = "bgezc";
                if (op == "blez") mnemonic = "blezc";
                if (op == "bgtz") mnemonic = "bgtzc";
                if (!mnemonic.empty() && word->field(0) != "$zero")
                    operands = pair(word->field(0), target);
            }
        }
        bool drop_slot = true;
        if (forbidden_slot) {
            // Labels do not occupy space. Across a section boundary, data, or
            // another transfer, the existing NOP is still needed.
            auto next = i + 2;
            while (next < code.size() && std::holds_alternative<PlannedLabel>(code[next])) ++next;
            const auto* following = next < code.size() ? std::get_if<IssuedInstruction>(&code[next]) : nullptr;
            drop_slot = following && following->flow == WordFlow::Next;
        }
        if (mnemonic.empty() || operands.empty() || unavailable_.contains(mnemonic) ||
            (!drop_slot && !remove_compare && options_.optimize_for != OptimizationGoal::Speed)) {
            selected.push_back(std::move(code[i]));
            continue;
        }
        auto compact = issued_word(mnemonic, operands);
        compact.targets = word->targets;
        compact.direct_callee = word->direct_callee;
        compact.effects = std::move(word->effects);
        compact.block = word->block;
        compact.directive_offset = word->directive_offset;
        compact.debug_mark = word->debug_mark;
        if (remove_compare) {
            compact.effects.reads = std::get<IssuedInstruction>(selected.back()).effects.reads;
            selected.pop_back();
        }
        selected.emplace_back(std::move(compact));
        if (drop_slot) ++i;
    }
    plan_.hazards.rebuild(std::move(selected));
}

void FunctionPlanner::select_pc_relative_addresses() {
    const auto& before = plan_.hazards.code();
    std::unordered_set<std::string_view> labels;
    std::uint64_t bound = 0;
    for (const auto& item : before) {
        if (const auto* label = std::get_if<PlannedLabel>(&item)) {
            labels.insert(label->name);
        } else if (const auto* directive = std::get_if<LayoutDirective>(&item)) {
            if (directive->new_part) return;
            bound += static_cast<std::uint64_t>(directive->alignment) - 1 + directive->bytes;
        } else {
            bound += 4ULL * std::get<IssuedInstruction>(item).width;
        }
    }
    const bool short_form = bound < (1U << 20);
    if (bound >= (1U << 30) || unavailable_.contains(short_form ? "addiupc" : "auipc"))
        return;

    const auto symbol = [](std::string_view field, std::string_view prefix) {
        if (!field.starts_with(prefix)) return std::string_view{};
        const auto close = field.find(')', prefix.size());
        if (close == field.npos) return std::string_view{};
        return field.substr(prefix.size(), close - prefix.size());
    };
    std::vector<PlannedCode> selected;
    for (std::size_t i = 0; i + 1 < before.size(); ++i) {
        const auto* high = std::get_if<IssuedInstruction>(&before[i]);
        const auto* low = std::get_if<IssuedInstruction>(&before[i + 1]);
        if (!high || !low || high->encoding || low->encoding ||
            high->block != low->block || !high->effects.resources.empty() ||
            !low->effects.resources.empty() || high->field_ends.size() != 2 ||
            low->field_ends.size() != 3 || high->field(0) != low->field(0) ||
            high->field(0) != low->field(1) ||
            (low->mnemonic != "addiu" && low->mnemonic != "daddiu"))
            continue;
        const auto target = high->mnemonic == "lui" ? symbol(high->field(1), "%hi(") :
            high->mnemonic == "lw" ? symbol(high->field(1), "%got(") :
            high->mnemonic == "ld" ? symbol(high->field(1), "%got_page(") : std::string_view{};
        if (!labels.contains(target) ||
            (symbol(low->field(2), "%lo(") != target &&
             symbol(low->field(2), "%got_ofst(") != target))
            continue;
        const IssuedInstruction* previous = nullptr;
        for (auto position = i; position != 0 && !previous;) {
            previous = std::get_if<IssuedInstruction>(&before[--position]);
        }
        if (previous && previous->form && previous->form->delay_slot) continue;

        if (selected.empty()) selected.assign(before.begin(), before.end());
        const auto make = [&](std::string_view mnemonic, std::string operands,
                              const IssuedInstruction& old) {
            auto word = issued_word(mnemonic, operands);
            word.block = old.block;
            word.directive_offset = old.directive_offset;
            word.effects = word_effects({}, mnemonic, false);
            word.effects.writes = old.effects.writes;
            return word;
        };
        const auto dest = std::string(high->field(0));
        const auto name = std::string(target);
        if (short_form) {
            selected[i] = make("addiupc", dest + ',' + name, *high);
            std::get<IssuedInstruction>(selected[i]).targets = {name};
            selected[i + 1] = LayoutDirective{};
        } else {
            selected[i] = make("auipc", dest + ",%pcrel_hi(" + name + ')', *high);
            auto lower = make(low->mnemonic, dest + ',' + dest + ",%pcrel_lo(" + name + "+4)", *low);
            lower.effects.reads = low->effects.reads;
            selected[i + 1] = std::move(lower);
        }
        ++i;
    }
    // Shrinking across an alignment directive can move a signed branch
    // across its exact range boundary. Keep the original placement there.
    if (selected.empty()) return;
    auto original = plan_.hazards.take_code();
    plan_.hazards.rebuild(std::move(selected));
    const auto& code = plan_.hazards.code();
    const bool separated_pair = std::ranges::any_of(std::views::iota(std::size_t{1}, code.size()),
        [&](std::size_t index) {
            const auto* upper = std::get_if<IssuedInstruction>(&code[index - 1]);
            const auto* lower = std::get_if<IssuedInstruction>(&code[index]);
            return upper && upper->mnemonic == "auipc" &&
                upper->operands.find("%pcrel_hi(") != std::string::npos &&
                (!lower || lower->operands.find("%pcrel_lo(") == std::string::npos);
        });
    if (separated_pair || !branch_overflows(code, plan_.entry_alignment).empty())
        plan_.hazards.rebuild(std::move(original));
}

void FunctionPlanner::relax_function_branches(const machine::Function& function) {
    const auto make = [&](std::string_view op, std::string_view operands) {
        auto word = issued_word(op, operands);
        word.effects = word_effects({}, op, false);
        return word;
    };
    const auto jump = [&](const std::string& dest, bool force_indirect) {
        std::vector<IssuedInstruction> result;
        machine::SymbolOperand symbol;
        symbol.name = dest;
        if (pic_ == PicModel::None && !far_calls() && !force_indirect) {
            result.push_back(make("j", dest));
        } else {
            if (!branch_scratch_available(function)) return result;
            if (pic_ == PicModel::Pic && !plan_.gp_setup) {
                diagnostics_.error(function.location, "internal error: MIPS long branch lacks a GOT base");
                return result;
            }
            const auto at = control_register("at");
            std::vector<machine::Instruction> code;
            append_jump_address(code, at, symbol, pic_ == PicModel::Pic);
            code.push_back(control_word(Opcode::LateJr, {}, {at}));
            for (const auto& selected : code) {
                const auto mnemonic = control_mnemonic(decode_opcode(selected.opcode));
                auto word = issued_word(mnemonic, control_operands(selected));
                word.effects = word_effects(selected, mnemonic, false);
                result.push_back(std::move(word));
            }
            result.back().targets = {dest};
        }
        return result;
    };
    relax_issued_branches(plan_.hazards, make, jump, [&] { return local_label(function); }, plan_.entry_alignment);
}

// After edge copies, a direct branch can reach a computed jump whose
// only other word is an empty delay slot. Issue the jump at the branch
// instead. The incoming slot still runs, but now after the register read.
static void thread_computed_jumps(HazardPass& hazards, unsigned limit) {
    auto code = hazards.records();
    std::unordered_map<std::string_view, const IssuedInstruction*> jumps;
    for (std::size_t i = 1; i + 1 < code.size(); ++i) {
        const auto* word = std::get_if<IssuedInstruction>(&code[i]);
        if (!word || word->opcode != InstructionCostId{Instruction::Jr} ||
            word->targets.size() < 2 || word->encoding || word->effects.reads.count() != 1) continue;
        const auto* slot = std::get_if<IssuedInstruction>(&code[i + 1]);
        if (!slot || !slot->nop() || slot->encoding || !slot->effects.resources.empty()) continue;
        for (auto j = i; j; --j) {
            const auto* label = std::get_if<PlannedLabel>(&code[j - 1]);
            if (!label) break;
            jumps.emplace(label->name, word);
        }
    }
    if (jumps.empty()) return;

    // Each copy brings all possible destinations into hazard analysis.
    // Bound the added edges linearly in the size of the original stream.
    std::uint64_t budget = std::uint64_t{limit} * code.size();
    bool changed = false;
    for (std::size_t i = 0; i + 1 < code.size(); ++i) {
        auto* word = std::get_if<IssuedInstruction>(&code[i]);
        if (!word || (word->opcode != InstructionCostId{Instruction::B} &&
                      word->opcode != InstructionCostId{Instruction::J}) ||
            word->targets.size() != 1 || word->encoding) continue;
        const auto found = jumps.find(word->targets.front());
        if (found == jumps.end()) continue;
        const auto& jump = *found->second;
        const auto* slot = std::get_if<IssuedInstruction>(&code[i + 1]);
        if (!slot || slot->width != 1 || (jump.effects.reads & slot->effects.writes).any() ||
            jump.targets.size() > budget) continue;
        budget -= jump.targets.size();
        auto copy = jump;
        copy.directive_offset = word->directive_offset;
        copy.block = word->block;
        copy.debug_mark = word->debug_mark;
        *word = std::move(copy);
        changed = true;
    }
    // In particular, the closer target read may need a load delay.
    if (changed) hazards.rebuild(hazards.take_code());
}

void FunctionPlanner::build_issued_stream(const machine::Function& function,
                                    const BlockTransfers& layout) {
    const auto& entity = hir_.function(function.source);
    plan_.probe_map.reset();
    plan_.block_probes = {};
    plan_.edge_probes = {};
    if (format_ == ObjectFormat::Elf && !managed_.probe_functions.empty() &&
        function.source.value < managed_.probe_functions.size()) {
        if (const auto* body = managed_.find(function.source);
            body && managed_.probe_functions[function.source.value].defined) {
            plan_.probe_map.emplace(managed_, *body, label_prefix(function) + ".probe",
                                    subtarget_.abi_info().address_bits / 8,
                                    options_.profile_sample_capture);
            plan_.probe_uncovered.assign(function.blocks.size(), false);
            for (const auto& block : layout.blocks) {
                for (const auto& edge : block.edges)
                    if (edge.speculative) plan_.probe_uncovered[edge.successor.value] = true;
            }
        }
    }
    if (!safe_assembly_text(function.symbol) ||
        (entity.section && !safe_assembly_text(*entity.section))) {
        diagnostics_.error(function.location,
                           "MIPS symbol or section is not representable by the assembler");
        return;
    }
    const auto symbol = assembly_symbol(function.symbol);
    const bool patch_function = std::ranges::any_of(
        function.blocks, [](const machine::Block& block) {
            return std::ranges::any_of(
                block.instructions, [](const machine::Instruction& instruction) {
                    return instruction.patch.has_value();
                });
        });
    const auto split_function = native::own_section(entity, options_);
    const auto section = entity.section
        ? *entity.section
        : patch_function
              ? ".text.cross.patch." + function.symbol
        : split_function
              ? std::string(
                    entity.temperature == hir::FunctionTemperature::Hot
                        ? ".text.hot."
                        : entity.temperature == hir::FunctionTemperature::Cold
                              ? ".text.unlikely."
                              : ".text.") + function.symbol
              : ".text";
    std::string section_error;
    const auto directive = assembly_section_directive(
        format_, {section, AssemblySectionKind::Code,
                  entity.section.has_value(),
                  entity.retain || hir_.retained_code_sections.contains(section),
                  entity.mergeable ? std::string_view(symbol)
                                   : std::string_view{}},
        section_error, options_.section_group);
    if (!directive) {
        diagnostics_.error(function.location, section_error);
        return;
    }
    plan_.directives << *directive << '\n';
    // ISA directives are scoped to the function, so an assembler's own ISA
    // and floating-point options apply again after it.
    plan_.directives << ".set push\n.set noreorder\n.set noat\n";
    if (pic_ == PicModel::None) plan_.directives << ".option pic0\n";
    if (subtarget_.has_feature(Feature::Rsp)) {
        plan_.directives << ".set arch=rsp\n";
    } else if (subtarget_.has_feature(Feature::Octeon)) {
        const auto arch = subtarget_.has_feature(Feature::HardFloat) ? "octeon3" :
            subtarget_.has_feature(Feature::Octeon2) ? "octeon2" :
            subtarget_.has_feature(Feature::OcteonPlus) ? "octeon+" : "octeon";
        plan_.directives << ".set arch=" << arch << '\n';
    } else if (subtarget_.has_feature(Feature::R5900Mult)) {
        plan_.directives << ".set arch=r5900\n";
    } else if (subtarget_.has_feature(Feature::GprMult)) {
        plan_.directives << ".set arch=r3900\n";
    } else if (subtarget_.has_feature(Feature::Vr54Macc)) {
        plan_.directives << ".set arch=vr5400\n";
    } else if (subtarget_.has_feature(Feature::Vr41Macc)) {
        plan_.directives << ".set arch=vr4130\n";
    } else if (const auto level = set_level(); !level.empty()) {
        plan_.directives << ".set " << level << '\n';
        // `.set mips32r2` also selects 32-bit FPRs, as in GNU as.
        if (level == "mips32r2" && subtarget_.has_feature(Feature::Fp64)) {
            plan_.directives << ".set fp=64\n";
        }
    }
    unsigned alignment_power = 2;
    if (options_.function_alignment != 0) {
        alignment_power = static_cast<unsigned>(
            std::countr_zero(options_.function_alignment));
    } else if (const auto preferred = subtarget_.function_alignment();
               preferred &&
               options_.optimize_for != OptimizationGoal::Size &&
               options_.optimize_for != OptimizationGoal::MinimumSize) {
        // The -mtune CPU's alignment for speed.
        alignment_power = std::max(
            alignment_power,
            static_cast<unsigned>(std::countr_zero(*preferred)));
    }
    alignment_power = std::max(
        alignment_power,
        static_cast<unsigned>(std::countr_zero(entity.minimum_alignment)));
    plan_.entry_alignment = 1U << alignment_power;
    plan_.directives << ".p2align " << alignment_power << '\n';
    std::string symbol_error;
    const auto symbol_directives = assembly_symbol_directives(
        format_, {symbol, entity.linkage == Linkage::Global, true,
                  entity.weak, assembly_visibility(entity.visibility),
                  entity.mergeable},
        symbol_error);
    if (!symbol_directives) {
        diagnostics_.error(function.location, symbol_error);
        return;
    }
    if (!symbol_directives->empty()) {
        plan_.directives << *symbol_directives << '\n';
    }
    const auto frame_directive =
        "\t.frame\t" +
        respell_registers(!plan_.anchor.empty() ? reg_name(plan_.anchor)
                          : function.frame.has_frame_pointer && !plan_.realignment
                              ? std::string("$fp")
                              : std::string("$sp"), numeric_gprs_) +
        ',' + std::to_string(plan_.frame_size) + ',' + respell_registers("$ra", numeric_gprs_) + '\n';
    plan_.directives << ".type " << symbol << ",@function\n"
            << ".ent " << symbol << '\n' << symbol << ":\n" << frame_directive;
    native::BlockProfile block_profile(!options_.profile_sample_use.empty(),
                                       subtarget_.abi_info().address_bits > 32);
    const auto profile_label = label_prefix(function) + ".profile";
    block_profile.begin(plan_.directives, profile_label);
    if (plan_.probe_map) plan_.probe_map->part(plan_.directives, false);
    // A naked function has no unwind description.
    plan_.cfi = (options_.unwind_tables || options_.asynchronous_unwind_tables ||
            debug_frames_) &&
           assembly_uses_dwarf_cfi(format_) && !entity.naked;
    const bool cfi = plan_.cfi && (!options_.unwind_records || debug_frames_);
    plan_.cfi_state = frame_cfi().entry();
    plan_.cfi_body = plan_.cfi_state;
    if (function.frame.program) {
        for (const auto& word : function.frame.program->prologue) {
            if (plan_.pinned_frame) {
                for (const auto& record : word.frame_unwind) frame_cfi().replay(plan_.cfi_body, record);
            } else {
                plan_.cfi_body = frame_cfi().after(plan_.cfi_body, *word.frame_effect);
            }
        }
    }
    if (debug_) {
        debug_->begin_function(function);
        debug_->parameter_layouts([&](const hir::Function& callee) -> std::optional<CallLayout> {
            const auto* abi = managed_abi_model(hir_, callee, subtarget_, options_);
            auto interface = abi ? classify_managed_interface(hir_, callee, subtarget_, *abi) : std::nullopt;
            if (!interface) return {};
            return std::move(interface->call);
        }, [](const std::string& name) -> std::optional<unsigned> {
            if (const auto reg = physical_register_id(name); reg && reg->value < 64) return reg->value;
            return {};
        }, true);
    }
    plan_.pending_location = function.location;
    plan_.pending_site.reset();
    plan_.epilogue_location = function.location;
    plan_.epilogue_site.reset();
    plan_.records.reset();
    if (options_.unwind_records && !entity.naked) {
        plan_.records.emplace(*options_.unwind_records, format_, diagnostics_, function.location,
            29, 31, [](std::string_view name) -> std::optional<unsigned> {
                if (const auto reg = physical_register_id(name)) return reg->value;
                return {};
            });
        plan_.records->begin(plan_.directives, native::unwind_label_prefix(format_, entity), plan_.cfi_body,
                             options_.asynchronous_unwind_tables);
    }
    if (cfi) frame_directives(false, [&](std::ostream& out) {
        out << ".cfi_startproc\n";
        if (function.frame.program) {
            for (const auto& record : function.frame.program->entry_unwind)
                frame_cfi().emit(out, record);
        }
    });
    if (!abi_model(function.abi)->interrupt.empty()) interrupt_frame(function, false);
    if (function.frame.program) {
        for (const auto& word : function.frame.program->before_prologue) {
            if (word.opcode == Opcode::LateLabel)
                code_label(std::get<machine::SymbolOperand>(word.operands.front()).name, true);
            else
                issue_target(function, word);
        }
    }
    if (function.frame.program && !function.frame.prologue_block) {
        if (plan_.pinned_frame) {
            for (const auto& word : function.frame.program->prologue) issue_target(function, word);
        } else {
            emit_frame_entry(function, *find_block(function, function.entry));
        }
        emit_gp_frame_entry(function);
    }
    // Entry homes run before a shrink-wrapped prologue.
    plan_.frame_active = !function.frame.prologue_block;
    if (!entity.naked) {

    }
    if (debug_) debug_boundary([this](std::ostream&) { debug_->end_prologue(); });
    plan_.epilogue_label = label_prefix(function) + ".return";
    prepare_variable_locations(function);

    // Each part ends with its own copy of the shared epilogue, if its
    // returns reach one.
    const auto emit_shared_epilogue = [&] {
        plan_.frame_active = true;
        // The epilogue keeps what the return leaves in registers it does
        // not restore.
        if (plan_.locations) {
            variable_locations(plan_.locations->at_exit([&](unsigned reg) {
                return reg != 29 && reg != 30 && reg != 31 &&
                       std::none_of(function.callee_saved_registers.begin(),
                                    function.callee_saved_registers.end(),
                                    [&](machine::PhysicalRegisterId saved) { return saved.value == reg; });
            }));
        }
        const auto& shared_epilogue = layout.shared_epilogues[plan_.emitting_cold];
        if (!shared_epilogue) return;
        code_label(plan_.epilogue_label);
        plan_.pending_location = plan_.epilogue_location;
        plan_.pending_site = plan_.epilogue_site;
        if (plan_.cfi) frame_directives(false, [&](std::ostream& out) {
            frame_cfi().transition(out, plan_.cfi_state, plan_.cfi_body);
        });
        emit_frame_exit(function, *shared_epilogue);
    };
    // The cold part (-freorder-blocks-and-partition) is a local function
    // of its own in .text.unlikely, with its own FDE.
    const auto cold_symbol = assembly_symbol(function.symbol + ".cold");
    const auto begin_cold_part = [&] {
        emit_shared_epilogue();
        block_profile.end(plan_.directives);
        if (plan_.probe_map) plan_.probe_map->end_part(plan_.directives);
        const auto cold_section = assembly_section_directive(
            format_, {native::own_section(entity, options_) ? ".text.unlikely." + function.symbol
                                          : std::string(".text.unlikely"),
                      AssemblySectionKind::Code, false, false, {}},
            section_error, options_.section_group);
        if (!cold_section) {
            diagnostics_.error(function.location, section_error);
            return;
        }
        if (cfi) frame_directives(false, [](std::ostream& out) { out << ".cfi_endproc\n"; });
        if (plan_.records) plan_.records->end(plan_.directives, symbol, true);
        if (debug_) {
            debug_boundary([this, cold_symbol](std::ostream& out) {
                debug_->split_function(out, cold_symbol);
            });
            if (plan_.issued_debug) plan_.issued_debug->split();
        }
        plan_.directives << ".end " << symbol << "\n.size " << symbol << ",.-" << symbol
                << '\n' << *cold_section << "\n.p2align 2\n.type " << cold_symbol
                << ",@function\n.ent " << cold_symbol << '\n' << cold_symbol
                << ":\n" << frame_directive;
        if (plan_.records) {
            plan_.records->begin(plan_.directives, native::unwind_label_prefix(format_, entity) + ".cold", plan_.cfi_body,
                                 options_.asynchronous_unwind_tables);
            plan_.cfi_state = plan_.cfi_body;
        }
        block_profile.begin(plan_.directives, profile_label + ".cold");
        if (plan_.probe_map) plan_.probe_map->part(plan_.directives, true);
        if (cfi) frame_directives(false, [&](std::ostream& out) {
            out << ".cfi_startproc\n";
            for (const auto& record : function.frame.program->entry_unwind)
                frame_cfi().emit(out, record);
            plan_.cfi_state = frame_cfi().entry();
            if (plan_.pinned_frame) frame_cfi().transition(out, plan_.cfi_state, plan_.cfi_body);
        });
        plan_.hazards.layout_directive({1, 0, true});
        plan_.emitting_cold = true;
        plan_.epilogue_label += ".cold";
        };

    for (const auto block_id : layout.emitted_blocks) {
        const auto* found = find_block(function, block_id);
        if (found->cold && !plan_.emitting_cold) begin_cold_part();
        plan_.emitting_block = found->id.value;
        const auto& planned = layout.block(block_id);
        if (plan_.locations) {
            // A donor without a later consumer ran before this block.
            // Its old location can still be present in the block prefix.
            for (const auto& [index, consumer] : planned.moved) {
                if (!consumer && index != 0)
                    plan_.deferred_locations.push_back(
                        {block_id.value, index, plan_.locations->written(found->instructions[index]),
                         block_id.value, index});
            }
        }
        const auto* resume = planned.resume ? &*planned.resume : nullptr;
        if (plan_.probe_map && !plan_.probe_uncovered[block_id.value] &&
            !(resume && resume->elide_original))
            plan_.block_probes = found->probes;
        code_label(block_label(function, found->id));
        block_profile.block(block_label(function, found->id), *found);
        for (const auto& label : function.labels) {
            if (label.block == found->id) {
                const auto& label_entity =
                    hir_.labels.at(label.label.value);
                code_label(hir::local_label_symbol(hir_, label_entity), label_entity.is_global);
                if (!label_entity.is_global) continue;
                const auto label_symbol =
                    assembly_symbol(label_entity.link_symbol);
                plan_.directives << ".globl " << label_symbol << '\n'
                        << ".type " << label_symbol << ",@function\n"
                        << label_symbol << ":\n";
            }
        }
        plan_.frame_active = plan_.framed[found->id.value];
        cfi_enter_block(function, found->id);
        if (function.frame.begins_at(found->id)) {
            const auto first = std::find_if_not(found->instructions.begin(),
                found->instructions.end(), [](const auto& value) {
                    return is_frame_entry(value) || prologue_save(value);
                });
            if (first != found->instructions.end()) {
                plan_.pending_location = first->location;
                plan_.pending_site = first->inline_site;
            }
            // The block in front of this one can have other locations.
            if (plan_.locations) show_locations(function, plan_.locations->before(found->id, 0), found->id, 0);
            emit_frame_entry(function, *found);
            emit_gp_frame_entry(function);
        }
        // The slot of a branch to this block can run its first words. A stop
        // at the statement that they begin still comes before it.
        const auto body = static_cast<std::size_t>(
            std::ranges::find_if_not(found->instructions, phi_instruction) - found->instructions.begin());
        const auto done = [&](std::size_t index) {
            const auto moved = planned.moved.find(index);
            return moved != planned.moved.end() ? !moved->second
                                                : resume && resume->elide_original && resume->instruction == index;
        };
        auto ahead = body;
        while (done(ahead)) ++ahead;
        for (std::size_t index = 0;
             index < found->instructions.size(); ++index) {
            const auto& value = found->instructions[index];
            if (is_frame_entry(value) ||
                in_frame_region(value, machine::FrameRegion::Epilogue)) continue;
            std::erase_if(plan_.deferred_locations, [&](const DeferredLocations& deferred) {
                return deferred.block == found->id.value && deferred.consumer < index;
            });
            if (const auto moved = planned.moved.find(index); moved != planned.moved.end()) {
                // Keep a moved operation's variable writes pending until
                // its planned consumer runs.
                if (plan_.locations && moved->second) {
                    const auto& consumer = *moved->second;
                    plan_.deferred_locations.push_back(
                        {consumer.block.value, consumer.index,
                         plan_.locations->written(value), found->id.value, index});
                }
                continue;
            }
            if (planned.advance_slot_before == index) {
                emit_delay_slot(function, planned.before_exit.front());
            }
            plan_.pending_location = value.location;
            plan_.pending_site = value.inline_site;
            plan_.emitting_index = index;
            if (plan_.locations) {
                if (plan_.locations->displaced(found->id, index)) plan_.pending_location.moved = true;
                auto state = plan_.locations->before(found->id, index);
                auto writing = plan_.locations->writing(found->id, index);
                if (ahead != body && index == ahead) {
                    const auto write = [&](std::size_t at) {
                        const auto places = plan_.locations->written(found->instructions[at]);
                        std::erase_if(writing, [&](const auto& entry) {
                            return std::ranges::find(places, entry.second) != places.end();
                        });
                    };
                    auto first = index;
                    for (; first > body; --first) {
                        const auto& word = found->instructions[first - 1];
                        if (word.location.file != value.location.file || word.location.line != value.location.line ||
                            word.inline_site != value.inline_site) break;
                    }
                    writing = plan_.locations->before(found->id, first);
                    for (auto at = first; at < ahead; ++at) write(at);
                    state = writing;
                    write(index);
                }
                // A group of selects is emitted together.
                if (options_.compare_select_fusion && value.kind == machine::InstructionKind::Target &&
                    decode_opcode(value.opcode) == Opcode::Select) {
                    for (auto next = index + 1; next < found->instructions.size() &&
                         found->instructions[next].kind == machine::InstructionKind::Target &&
                         decode_opcode(found->instructions[next].opcode) == Opcode::Select;
                         ++next) {
                        state = common_locations(state, plan_.locations->before(found->id, next));
                        writing = common_locations(writing, plan_.locations->writing(found->id, next));
                    }
                }
                show_locations(function, std::move(state), found->id, index, std::move(writing));
            }
            if (value.kind == machine::InstructionKind::Return &&
                !direct_return()) {
                plan_.epilogue_location = value.location;
                plan_.epilogue_site = value.inline_site;
            }
            if (value.kind == machine::InstructionKind::Target || value.kind == machine::InstructionKind::Copy) {
                // A forwarded edge resumes at another block's label.
                const bool resumes_here = resume && resume->instruction == index &&
                    !resume->fused_compare && !resume->forward;
                if (resumes_here && resume->elide_original) {
                    code_label(planned.resume_name);
                    continue;
                }
                if (const auto selected = planned.programs.find(index); selected != planned.programs.end()) {
                    for (const auto& word : selected->second.selected) emit_local_word(function, word);
                    if (value.opcode != Opcode::Patch) {
                        index += selected->second.consumed - 1;
                        continue;
                    }
                }
                if (value.kind == machine::InstructionKind::Copy) {
                    emit_copy(function, value);
                } else {
                    const auto condition = planned.conditions.find(index);
                    issue_target(function, value,
                                 condition == planned.conditions.end() ? nullptr : &condition->second);
                }
                if (resumes_here) {
                    code_label(planned.resume_name);
                }
            } else if (value.kind == machine::InstructionKind::Call) {
                emit_selected_call(function, value, planned.calls.at(index));
                if (value.tail_transfer) index = after_call(*found, index);
            } else {
                const auto& transfer = planned.condition_branch ? *planned.condition_branch : value;
                if (planned.condition_branch) {
                    for (const auto& prefix : planned.before_exit) {
                        plan_.pending_location = prefix.location;
                        plan_.pending_site = prefix.inline_site;
                        if (prefix.kind == machine::InstructionKind::Copy) {
                            emit_copy(function, prefix);
                        } else {
                            issue_target(function, prefix);
                        }
                    }
                    plan_.pending_location = transfer.location;
                    plan_.pending_site = transfer.inline_site;
                }
                const auto resume_after_compare =
                    resume && resume->instruction == index && resume->fused_compare
                        ? planned.resume_name : std::string{};
                const auto slot = plan_exit_slot(function, planned, transfer);
                emit_terminator(function, layout, transfer, found->id, slot,
                                resume_after_compare);
            }
        }
        std::erase_if(plan_.deferred_locations, [&](const DeferredLocations& deferred) {
            return deferred.block == found->id.value;
        });
        plan_.block_probes = {};
    }

    emit_shared_epilogue();
    plan_.locations.reset();
    plan_.deferred_locations.clear();
    if (plan_.gp_used && !plan_.gp_setup) {
        diagnostics_.error(function.location,
                           "internal error: MIPS function reads $gp it did not set up");
    }
    native::finish_function_code(plan_.emitted_instructions != 0, [&](const auto& trap) {
        emit_terminator(function, layout, trap, function.entry, {});
    });
    block_profile.end(plan_.directives);
    if (plan_.probe_map) plan_.probe_map->end_part(plan_.directives);
    if (cfi) frame_directives(false, [](std::ostream& out) { out << ".cfi_endproc\n"; });
    if (debug_) {
        describe_homes(function);
        debug_boundary([this, id = function.source, symbol, cfi](std::ostream& out) {
            out << debug_->end_function(id, symbol, cfi) << ":\n";
        });
    }
    const auto& part = plan_.emitting_cold ? cold_symbol : symbol;
    if (plan_.records) plan_.records->end(plan_.directives, part, true);
    plan_.directives << ".end " << part << "\n.size " << part << ",.-"
            << part << "\n.set reorder\n.set pop\n";
    block_profile.emit(plan_.directives);
    if (plan_.probe_map) plan_.probe_map->emit(plan_.directives);
    plan_.active_signature.reset();
    if (options_.thread_jumps && options_.thread_jumps_limit &&
        options_.optimize_for == OptimizationGoal::Speed &&
        !function.labels.empty() && !hir_.function(function.source).naked)
        thread_computed_jumps(plan_.hazards, options_.thread_jumps_limit);
}

// Reports the frame homes that hold variables in all of the body: the
// slots of MIR objects and the spill homes of unassigned parameter values.
// With exact call-frame information they are given from the CFA, so they
// also hold around a shrink-wrapped frame.
void FunctionPlanner::describe_homes(const machine::Function& function) {
    if (!debug_->variables() || hir_.function(function.source).naked) return;
    const auto base = plan_.local_frame_base;
    // A realigned $fp has no fixed distance from the CFA.
    if (plan_.cfi && !plan_.realignment) debug_->frame_base(base, plan_.frame_size);
    else if (function.frame.prologue_block) return;
    for (std::uint32_t index = 0; index < function.stack_slots.size(); ++index) {
        const auto& slot = function.stack_slots[index];
        if (slot.address_home) {
            const auto& home = function.stack_slots[slot.address_home->value];
            if (!home.elided && home.frame_offset)
                debug_->slot_home(index, slot.name, base, *home.frame_offset, false, true);
        } else if (slot.kind == machine::StackSlotKind::Local && !slot.elided &&
                   slot.frame_offset) {
            // A shared local holds others outside its lifetime.
            debug_->slot_home(index, slot.name, base, *slot.frame_offset, false, false, slot.frame_color.has_value());
        }
    }
    const auto* entry = find_block(function, function.entry);
    if (!entry) return;
    const auto& parameters = hir_.function(function.source).parameters;
    const auto parameter_home = [&](std::uint64_t index, const machine::StackSlot& slot, bool indirect) {
        auto offset = *slot.frame_offset;
        // A narrow value is at the end of its word on a big-endian target.
        const auto bytes = indirect || index >= parameters.size() ? std::optional<std::uint64_t>{}
            : hir::natural_size(hir_, parameters[index].type, subtarget_.target());
        if (bytes && *bytes < slot.size && subtarget_.target().data_layout.byte_order == ByteOrder::Big)
            offset += static_cast<std::int32_t>(slot.size - *bytes);
        debug_->parameter_home(index, base, offset, indirect);
    };
    for (const auto& instruction : entry->instructions) {
        // A stack argument captured after a call only occupies its spill
        // home from that capture on. VariableLocations tracks that range.
        if (instruction.kind == machine::InstructionKind::Call) break;
        if (instruction.source_parameter && !instruction.parameter_byte_offset && instruction.may_store &&
            !instruction.operands.empty()) {
            if (const auto* cell = std::get_if<machine::StackSlotOperand>(&instruction.operands.front())) {
                const auto& slot = function.stack_slots[cell->slot.value];
                if (slot.spill_for && !slot.elided && slot.frame_offset)
                    parameter_home(*instruction.source_parameter, slot, instruction.parameter_address);
            }
            continue;
        }
        if ((!instruction.source_parameter &&
             (instruction.opcode != Opcode::Parameter && instruction.opcode != Opcode::Fparameter)) ||
            instruction.parameter_byte_offset || instruction.defs.empty())
            continue;
        const auto value = instruction.defs.front();
        if (value.kind != machine::RegisterKind::Virtual ||
            (value.id < function.virtual_register_assignments.size() &&
             function.virtual_register_assignments[value.id]))
            continue;
        const auto* home = spill_slot(function, value);
        if (!home || home->elided || !home->frame_offset) continue;
        parameter_home(
            instruction.source_parameter ? *instruction.source_parameter : std::get<machine::ImmediateOperand>(instruction.operands.front()).value,
            *home, instruction.parameter_address);
    }
}

} // namespace cross::mips::detail
