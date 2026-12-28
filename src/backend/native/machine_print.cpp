// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/machine_print.hpp"

#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "middle/hir.hpp"
#include "model/model.hpp"

#include <algorithm>
#include <array>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>

namespace cross::native {
namespace {

constexpr std::array<std::string_view, 3> point_names{"selection",
                                                      "allocation", "final"};

std::string_view kind_name(machine::InstructionKind kind) {
    using Kind = machine::InstructionKind;
    switch (kind) {
    case Kind::Target: return "target";
    case Kind::Copy: return "copy";
    case Kind::Call: return "call";
    case Kind::Branch: return "branch";
    case Kind::ConditionalBranch: return "conditional-branch";
    case Kind::IndirectBranch: return "indirect-branch";
    case Kind::Return: return "return";
    case Kind::Unreachable: return "unreachable";
    case Kind::Trap: return "trap";
    case Kind::ImplicitDef: return "implicit-def";
    case Kind::Scratch: return "scratch";
    }
    return "?";
}

std::string_view class_name(machine::VirtualRegisterClass value) {
    using Class = machine::VirtualRegisterClass;
    switch (value) {
    case Class::Integer: return "integer";
    case Class::Floating: return "floating";
    case Class::Vector: return "vector";
    case Class::Memory: return "memory";
    }
    return "?";
}

std::string_view slot_kind_name(machine::StackSlotKind kind) {
    using Kind = machine::StackSlotKind;
    switch (kind) {
    case Kind::Local: return "local";
    case Kind::Spill: return "spill";
    case Kind::OutgoingArgument: return "outgoing-argument";
    case Kind::IncomingArgument: return "incoming-argument";
    case Kind::CalleeSave: return "callee-save";
    }
    return "?";
}

std::string_view frame_operation_name(machine::FrameOperation operation) {
    using Operation = machine::FrameOperation;
    switch (operation) {
    case Operation::AdjustStack: return "adjust-stack";
    case Operation::CopyBase: return "copy-base";
    case Operation::Save: return "save";
    case Operation::Restore: return "restore";
    }
    return "?";
}

std::string block_name(machine::BlockId id) {
    return "bb" + std::to_string(id.value);
}

std::string slot_name(machine::StackSlotId id) {
    return "slot" + std::to_string(id.value);
}

class Writer {
public:
    Writer(std::ostream& out, const machine::Function& function,
           const MachineNames& names, const hir::Module& module)
        : out_(out), function_(function), names_(names), module_(module) {}

    void write() {
        out_ << "function " << function_.symbol << '\n';
        if (const auto* abi = function_.abi.valid()
                ? model_registry().find_abi(function_.abi) : nullptr) {
            out_ << "  abi " << abi->canonical_name << '\n';
        }
        out_ << "  entry " << block_name(function_.entry) << '\n';
        if (!function_.layout.empty()) {
            out_ << "  layout";
            for (const auto id : function_.layout) out_ << ' ' << block_name(id);
            out_ << '\n';
        }
        for (std::size_t id = 0; id < function_.virtual_registers.size(); ++id) {
            virtual_register(id);
        }
        for (const auto& slot : function_.stack_slots) stack_slot(slot);
        frame();
        for (const auto& label : function_.labels) {
            out_ << "  label "
                 << (label.label.value < module_.labels.size()
                         ? module_.labels[label.label.value].source_name
                         : std::to_string(label.label.value))
                 << ' ' << block_name(label.block) << '\n';
        }
        for (std::size_t index = 0; index < function_.jump_tables.size(); ++index) {
            const auto& table = function_.jump_tables[index];
            out_ << "  jump-table " << index << " base " << table.base
                 << (table.bounded ? " bounded" : "") << " fallback "
                 << block_name(table.fallback) << " entries";
            for (const auto entry : table.entries) out_ << ' ' << block_name(entry);
            out_ << '\n';
        }
        // The blocks in layout order, then any the layout omits.
        std::vector<bool> placed(function_.blocks.size());
        for (const auto id : function_.layout) {
            if (id.value >= placed.size() || placed[id.value]) continue;
            placed[id.value] = true;
            block(function_.blocks[id.value]);
        }
        for (std::size_t index = 0; index < placed.size(); ++index) {
            if (!placed[index]) block(function_.blocks[index]);
        }
    }

private:
    std::string physical(machine::PhysicalRegisterId id,
                         machine::IntegerMode mode) const {
        const auto name = names_.physical_register(id, mode);
        return '$' + (name.empty() ? std::to_string(id.value) : name);
    }

    std::string opcode(machine::TargetOpcodeId id) const {
        const auto name = names_.opcode(id);
        return name.empty() ? "opcode." + std::to_string(id.value)
                            : std::string(name);
    }

    void reg(machine::Register value) {
        if (value.kind == machine::RegisterKind::Physical) {
            out_ << physical({value.id}, value.mode);
        } else {
            out_ << '%' << value.id;
        }
        out_ << ":i" << value.mode.bits;
        if (value.kind == machine::RegisterKind::Virtual &&
            value.id < function_.virtual_register_assignments.size()) {
            if (const auto assigned =
                    function_.virtual_register_assignments[value.id]) {
                out_ << '(' << physical(*assigned, value.mode) << ')';
            }
        }
        if (value.kind == machine::RegisterKind::Virtual) {
            if (const auto home = machine::home_register(function_, value.id)) {
                out_ << "(home " << physical(*home, value.mode) << ')';
            }
        }
    }

    void registers(std::string_view label,
                   std::span<const machine::Register> values) {
        out_ << label << '(';
        for (std::size_t index = 0; index < values.size(); ++index) {
            if (index != 0) out_ << ", ";
            reg(values[index]);
        }
        out_ << ')';
    }

    template <typename Value>
    void numbers(std::string_view label, const Value& values) {
        if (values.empty()) return;
        out_ << label << '(';
        for (std::size_t index = 0; index < values.size(); ++index) {
            out_ << (index != 0 ? ", " : "") << values[index];
        }
        out_ << ')';
    }

    void offset(std::int64_t value) {
        if (value > 0) out_ << '+';
        if (value != 0) out_ << value;
    }

    void immediate(const machine::ImmediateOperand& value) {
        const unsigned bits = value.mode.bits;
        if (value.high != 0 || bits > 64) {
            std::ostringstream text;
            text << std::hex;
            if (value.high != 0) {
                text << value.high << std::setw(16) << std::setfill('0');
            }
            text << value.value;
            out_ << "0x" << text.str();
        } else if (value.is_signed && bits != 0) {
            const unsigned shift = 64U - bits;
            out_ << (static_cast<std::int64_t>(value.value << shift) >> shift);
        } else {
            out_ << value.value;
        }
        if (bits != 0) out_ << ':' << (value.is_signed ? 's' : 'u') << bits;
    }

    void relocation(machine::TargetRelocationId id) {
        if (id.value && names_.relocation)
            out_ << " reloc(" << names_.relocation(id) << ')';
    }

    void operand(const machine::Operand& value) {
        if (const auto* item = std::get_if<machine::RegisterOperand>(&value)) {
            reg(item->value);
        } else if (const auto* constant =
                       std::get_if<machine::ImmediateOperand>(&value)) {
            immediate(*constant);
        } else if (const auto* symbol =
                       std::get_if<machine::SymbolOperand>(&value)) {
            out_ << '@' << symbol->name;
            offset(symbol->addend);
            relocation(symbol->relocation);
        } else if (const auto* pool = std::get_if<machine::LiteralPoolOperand>(&value)) {
            switch (pool->kind) {
            case machine::LiteralPoolKind::Integer: out_ << "integer-pool("; break;
            case machine::LiteralPoolKind::Floating: out_ << "float-pool("; break;
            case machine::LiteralPoolKind::Vector: out_ << "vector-pool("; break;
            case machine::LiteralPoolKind::BytePattern: out_ << "byte-pattern-pool("; break;
            }
            immediate(pool->value);
            for (const auto word : pool->trailing_words) out_ << ',' << word;
            out_ << ')';
            offset(pool->addend);
            relocation(pool->relocation);
        } else if (const auto* target =
                       std::get_if<machine::BlockOperand>(&value)) {
            out_ << block_name(target->target);
        } else if (const auto* stack = std::get_if<machine::AbiStackOperand>(&value)) {
            out_ << (stack->area == machine::AbiStackArea::Incoming ? "incoming" : "outgoing");
            offset(stack->offset);
        } else if (const auto* address = std::get_if<machine::FrameAddressOperand>(&value)) {
            out_ << '[';
            reg(address->base);
            offset(address->offset);
            out_ << ']';
        } else {
            const auto& slot = std::get<machine::StackSlotOperand>(value);
            out_ << slot_name(slot.slot);
            offset(slot.offset);
            if (slot.mode.valid()) out_ << ":i" << slot.mode.bits;
        }
    }

    void memory(const mir::MemoryAccess& access) {
        const auto& address = access.address;
        out_ << " memory(";
        switch (address.base) {
        case mir::MemoryAddress::Base::Slot: out_ << "mir.slot" << address.id; break;
        case mir::MemoryAddress::Base::Object:
            out_ << '@' << module_.object({address.id}).link_symbol;
            break;
        case mir::MemoryAddress::Base::Value: out_ << "mir.v" << address.id; break;
        }
        if (address.index) {
            out_ << "+mir.v" << address.index->value << '*' << address.scale;
        }
        offset(address.offset);
        out_ << " size " << access.size;
        if (address.addressed) out_ << " addressed";
        out_ << ')';
    }

    void frame_effect(const machine::FrameEffect& effect) {
        out_ << " frame(" << frame_operation_name(effect.operation) << " base ";
        reg(effect.base);
        if (effect.destination) {
            out_ << " to ";
            reg(*effect.destination);
        }
        if (effect.stack_delta != 0) out_ << " delta " << effect.stack_delta;
        if (effect.update == machine::FrameUpdate::BeforeMemory) {
            out_ << " update-before";
        } else if (effect.update == machine::FrameUpdate::AfterMemory) {
            out_ << " update-after";
        }
        for (const auto& transfer : effect.transfers) {
            out_ << ", ";
            reg(transfer.reg);
            out_ << " at " << transfer.offset;
            if (transfer.slot) out_ << ' ' << slot_name(*transfer.slot);
        }
        out_ << ')';
    }

    void frame_unwind(std::span<const machine::FrameUnwindRecord> records) {
        for (const auto& record : records) {
            static constexpr std::string_view names[] = {
                "cfa", "cfa-register", "cfa-offset", "offset", "restore", "undefined",
                "seh-push", "seh-alloc", "seh-frame", "seh-save", "seh-save-xmm",
                "seh-end-prologue",
            };
            out_ << " unwind(" << names[static_cast<unsigned>(record.kind)]
                 << ' ' << record.reg << ' ' << record.offset;
            if (record.anchor_home)
                out_ << " anchor-home(" << record.anchor_home->first << ' ' << record.anchor_home->second << ')';
            out_ << ')';
        }
    }

    void instruction(const machine::Instruction& value, std::string_view indent) {
        out_ << indent;
        if (!value.defs.empty()) {
            for (std::size_t index = 0; index < value.defs.size(); ++index) {
                if (index != 0) out_ << ", ";
                reg(value.defs[index]);
            }
            out_ << " = ";
        }
        if (value.kind == machine::InstructionKind::Target) {
            out_ << opcode(value.opcode);
        } else {
            out_ << kind_name(value.kind);
            if (value.opcode.valid()) out_ << " [" << opcode(value.opcode) << ']';
        }
        std::vector<machine::Register> operand_registers;
        for (std::size_t index = 0; index < value.operands.size(); ++index) {
            out_ << (index == 0 ? " " : ", ");
            operand(value.operands[index]);
            if (const auto* item =
                    std::get_if<machine::RegisterOperand>(&value.operands[index])) {
                operand_registers.push_back(item->value);
            }
        }
        // Uses that the register operands already show are not repeated.
        if (value.uses != operand_registers) registers(" uses", value.uses);
        if (!value.clobbers.empty()) registers(" clobbers", value.clobbers);
        for (const auto id : value.required_homes) out_ << " needs-home(%" << id.value << ')';
        for (const auto& operand : value.allocation_operands) {
            constexpr std::string_view kinds[] = {"prefer", "preserve-low-bits", "read-after-write", "storage-copy"};
            out_ << ' ' << kinds[static_cast<unsigned>(operand.kind)] << "(def"
                 << operand.pair.definition << ", use" << operand.pair.use;
            if (operand.when_dead) out_ << " if dead use" << *operand.when_dead;
            out_ << ')';
        }
        for (const auto& reservation : value.register_reservations) {
            constexpr std::string_view scopes[] = {"across", "uses", "defs", "phi-uses", "phi-defs"};
            out_ << " reserve(" << physical(reservation.unit, machine::i64) << ' '
                 << scopes[static_cast<unsigned>(reservation.scope)];
            if (reservation.exempt) out_ << " except %" << reservation.exempt->value;
            out_ << ')';
        }
        if (!value.ties.empty()) {
            out_ << " ties(";
            for (std::size_t index = 0; index < value.ties.size(); ++index) {
                const auto& tie = value.ties[index];
                out_ << (index ? ", " : "") << "def" << tie.definition
                     << "=use" << tie.use;
            }
            out_ << ')';
        }
        if (!value.constraints.empty()) {
            out_ << " constraints(";
            for (std::size_t index = 0; index < value.constraints.size(); ++index) {
                const auto& constraint = value.constraints[index];
                const bool def = constraint.role == machine::OperandConstraint::Role::Def;
                const auto& operands = def ? value.defs : value.uses;
                out_ << (index != 0 ? ", " : "") << (def ? "def" : "use")
                     << constraint.index;
                switch (constraint.kind) {
                case machine::OperandConstraint::Kind::Fixed:
                    out_ << " fixed "
                         << physical(constraint.unit,
                                     constraint.index < operands.size()
                                         ? operands[constraint.index].mode
                                         : machine::i64);
                    break;
                case machine::OperandConstraint::Kind::Subset:
                    out_ << " subset " << constraint.subset;
                    break;
                case machine::OperandConstraint::Kind::Early: out_ << " early"; break;
                }
            }
            out_ << ')';
        }
        if (!value.call_preserved_views.empty()) {
            registers(" preserved", value.call_preserved_views);
        }
        if (!value.live_across_call.empty()) {
            registers(" live-across", value.live_across_call);
        }
        if (value.condition_predicate.valid()) {
            out_ << " predicate " << opcode(value.condition_predicate);
        }
        if (value.patch) {
            out_ << " patch " << value.patch->identity << " bits "
                 << value.patch->field_bits;
            if (const auto& sink = value.patch->sink) {
                out_ << " sink @" << module_.object(sink->object).link_symbol;
                if (sink->offset != 0) out_ << '+' << sink->offset;
            }
        }
        if (value.direct_callee) {
            out_ << " callee " << module_.function(*value.direct_callee).link_symbol;
        }
        if (value.call_signature) {
            out_ << " signature " << hir::type_name(module_, *value.call_signature);
        }
        if (!value.call_argument_types.empty()) {
            out_ << " argument-types(";
            for (std::size_t index = 0; index < value.call_argument_types.size(); ++index) {
                out_ << (index != 0 ? ", " : "")
                     << hir::type_name(module_, value.call_argument_types[index]);
            }
            out_ << ')';
        }
        numbers(" argument-pieces", value.call_argument_pieces);
        numbers(" argument-alignments", value.call_memory_alignments);
        if (value.result_slot) out_ << " result-slot " << slot_name(*value.result_slot);
        if (value.returned_memory_alignment != 0) {
            out_ << " returned-alignment " << value.returned_memory_alignment;
        }
        if (value.variadic_state.valid()) {
            out_ << " variadic-state " << value.variadic_state.value;
        }
        if (value.input_projection) {
            out_ << " projection " << value.input_projection->bit_width
                 << " bits at " << value.input_projection->bit_offset;
        }
        if (value.parameter_slot) {
            out_ << " parameter-slot " << slot_name(*value.parameter_slot);
        }
        if (value.parameter_byte_offset) {
            out_ << " parameter-offset " << *value.parameter_byte_offset;
        }
        if (value.parameter_address) out_ << " parameter-address";
        if (value.parameter_memory) out_ << " parameter-memory";
        if (value.memory) memory(*value.memory);
        if (value.result_extension == machine::ExtensionKind::Zero) {
            out_ << " extend zero";
        } else if (value.result_extension == machine::ExtensionKind::Sign) {
            out_ << " extend sign";
        }
        if (value.result_composition == machine::ResultComposition::Pieces) {
            out_ << " result-pieces";
        }
        if (value.may_load) out_ << " load";
        if (value.may_store) out_ << " store";
        if (value.may_be_unaligned) out_ << " unaligned";
        if (value.has_side_effects) out_ << " side-effects";
        if (value.may_trap) out_ << " may-trap";
        if (value.must_tail) out_ << " musttail";
        if (value.tail_transfer) out_ << " tail-transfer";
        if (value.frame_effect) frame_effect(*value.frame_effect);
        frame_unwind(value.frame_unwind);
        out_ << '\n';
        if (value.delay_slot) {
            out_ << indent << "  delay-slot ";
            instruction(*value.delay_slot, "");
        }
        if (value.local_program) {
            out_ << indent << "  local-program\n";
            const auto inner = std::string(indent) + "    ";
            for (const auto& word : *value.local_program) instruction(word, inner);
        }
    }

    void virtual_register(std::size_t id) {
        const auto mode = function_.virtual_registers[id];
        out_ << "  %" << id << ":i" << mode.bits;
        if (id < function_.virtual_register_classes.size()) {
            out_ << ' ' << class_name(function_.virtual_register_classes[id]);
        }
        if (id < function_.virtual_register_assignments.size()) {
            if (const auto assigned = function_.virtual_register_assignments[id]) {
                out_ << " -> " << physical(*assigned, mode);
            }
        }
        if (const auto home = machine::home_register(function_, static_cast<std::uint32_t>(id))) {
            out_ << " home " << physical(*home, mode);
        }
        if (id < function_.rematerialized_immediates.size()) {
            if (const auto& constant = function_.rematerialized_immediates[id]) {
                out_ << " remat ";
                immediate(*constant);
            }
        }
        if (id < function_.rematerialized_definitions.size() &&
            function_.rematerialized_definitions[id]) {
            out_ << " remat";
        }
        out_ << '\n';
    }

    void stack_slot(const machine::StackSlot& slot) {
        out_ << "  " << slot_name(slot.id) << ' ' << slot_kind_name(slot.kind)
             << " size " << slot.size << " align " << slot.alignment;
        if (slot.frame_offset) out_ << " offset " << *slot.frame_offset;
        if (slot.frame_color) out_ << " color " << *slot.frame_color;
        if (slot.spill_for) out_ << " spill-for %" << slot.spill_for->value;
        if (slot.saved_register) {
            out_ << " saved ";
            reg(*slot.saved_register);
        }
        if (slot.hard_register) {
            out_ << " register-view " << slot.hard_register->value;
        }
        if (slot.address_home) {
            out_ << " address-home " << slot_name(*slot.address_home);
        }
        if (slot.elided) out_ << " elided";
        if (!slot.name.empty()) out_ << " \"" << slot.name << '"';
        out_ << '\n';
    }

    void frame() {
        const auto& frame = function_.frame;
        out_ << "  frame stack-align " << frame.stack_alignment << " locals "
             << frame.local_size << " outgoing " << frame.outgoing_argument_size
             << " outgoing-align " << frame.outgoing_argument_alignment;
        // Storage that no operand reads at a width is named at 64 bits.
        if (frame.cfa_anchor_register) {
            out_ << " cfa-anchor " << physical(*frame.cfa_anchor_register, machine::i64);
        }
        if (frame.prologue_block) {
            out_ << " prologue-block " << block_name(*frame.prologue_block);
            for (auto block : frame.other_prologues) out_ << " prologue-block " << block_name(block);
            for (auto block : frame.early_epilogues) out_ << " epilogue-block " << block_name(block);
        }
        if (frame.has_frame_pointer) out_ << " frame-pointer";
        if (frame.elide_incoming_saves) out_ << " elide-incoming-saves";
        if (frame.finalized) out_ << " finalized";
        out_ << '\n';
        if (!function_.callee_saved_registers.empty()) {
            out_ << "  callee-saved";
            for (const auto id : function_.callee_saved_registers) {
                out_ << ' ' << physical(id, machine::i64);
            }
            out_ << '\n';
        }
        if (!frame.program) return;
        const auto& program = *frame.program;
        out_ << "  frame-program stack-pointer ";
        reg(program.stack_pointer);
        out_ << " size " << program.stack_size << " entry-align "
             << program.entry_alignment << " entry-residue "
             << program.entry_stack_residue << " body-align "
             << program.body_alignment << '\n';
        if (program.addresses) {
            out_ << "  frame-addresses local ";
            operand(program.addresses->local);
            out_ << " return-address ";
            operand(program.addresses->return_address);
            out_ << '\n';
        }
        out_ << "  prologue";
        frame_unwind(program.entry_unwind);
        out_ << '\n';
        for (const auto& value : program.before_prologue) instruction(value, "    ");
        for (const auto& value : program.prologue) instruction(value, "    ");
        for (const auto& value : program.after_prologue) instruction(value, "    ");
        out_ << "  epilogue\n";
        for (const auto& value : program.epilogue) instruction(value, "    ");
    }

    void block(const machine::Block& value) {
        out_ << block_name(value.id);
        if (!value.label.empty()) out_ << " \"" << value.label << '"';
        if (!value.predecessors.empty()) {
            out_ << " preds";
            for (const auto id : value.predecessors) out_ << ' ' << block_name(id);
        }
        if (!value.successors.empty()) {
            out_ << " succs";
            for (const auto id : value.successors) out_ << ' ' << block_name(id);
        }
        if (const auto samples = value.sampled_executions()) out_ << " count " << *samples;
        if (value.cold) out_ << " cold";
        if (!value.reachable) out_ << " unreachable";
        out_ << '\n';
        for (const auto& item : value.instructions) instruction(item, "  ");
        for (const auto& program : value.edge_programs) {
            out_ << "  edge ";
            if (program.target) out_ << block_name(*program.target);
            else out_ << "before-branch";
            out_ << '\n';
            for (const auto& item : program.instructions) instruction(item, "    ");
        }
    }

    std::ostream& out_;
    const machine::Function& function_;
    const MachineNames& names_;
    const hir::Module& module_;
};

} // namespace

void print_machine_function(std::ostream& out,
                            const machine::Function& function,
                            const MachineNames& names,
                            const hir::Module& module) {
    Writer(out, function, names, module).write();
}

MachinePrinter::MachinePrinter(const CompilerOptions& options,
                               MachineNames names, const hir::Module& module,
                               Diagnostics& diagnostics)
    : requests_(options.print_machine_after), names_(names), module_(module),
      diagnostics_(diagnostics) {}

bool MachinePrinter::requested(std::string_view name) const {
    return std::any_of(requests_.begin(), requests_.end(),
                       [&](const std::string& request) {
                           return request == "all" || request == name;
                       });
}

void MachinePrinter::print(MachinePoint point,
                           const machine::Function& function) const {
    print(point_names[static_cast<std::size_t>(point)], function, true);
}

void MachinePrinter::print(std::string_view name,
                           const machine::Function& function,
                           bool changed) const {
    if (!requested(name)) return;
    std::ostringstream text;
    text << "# Machine IR after " << name << (changed ? "\n" : " (unchanged)\n");
    print_machine_function(text, function, names_, module_);
    text << '\n';
    std::cerr << text.str();
}

void MachinePrinter::check(std::span<const MachinePassInfo> passes) const {
    if (requests_.empty()) return;
    std::vector<std::string_view> known(point_names.begin(), point_names.end());
    for (const auto& pass : passes) known.push_back(pass.name);
    for (const auto& request : requests_) {
        if (request == "all" ||
            std::find(known.begin(), known.end(), request) != known.end()) {
            continue;
        }
        std::string message = "unknown Machine IR pass '" + request +
                              "' in '--print-machine-after'";
        std::string_view suggestion;
        std::size_t best = std::numeric_limits<std::size_t>::max();
        for (const auto name : known) {
            if (const auto distance = edit_distance(request, name); distance < best) {
                best = distance;
                suggestion = name;
            }
        }
        if (best <= 3) message += "; did you mean '" + std::string(suggestion) + "'?";
        diagnostics_.command_error(message);
    }
}

void MachinePrinter::begin(std::span<const MachinePassInfo> passes,
                           const machine::Function& function) const {
    // The first pipeline that runs reports unknown names; later ones see
    // its error.
    if (diagnostics_.errors() == 0) check(passes);
    print(MachinePoint::Selection, function);
}

void MachinePrinter::after(const MachinePassInfo& pass,
                           const machine::Function& function, bool changed,
                           bool stage_ends) const {
    print(pass.name, function, changed);
    if (stage_ends && pass.stage == MachineStage::RegisterAllocation) {
        print(MachinePoint::Allocation, function);
    }
}

} // namespace cross::native
