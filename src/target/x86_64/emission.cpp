// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/emission.hpp"
#include "backend/native/block_profile.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/literal_pool.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/partition.hpp"
#include "backend/native/register_file.hpp"
#include "backend/native/shared_endings.hpp"
#include "backend/native/symbols.hpp"
#include "backend/native/tls.hpp"
#include "backend/native/unwind_records.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/mir_permutation.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/assembly_format.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/assembly_emitter.hpp"
#include "target/x86_64/expansion_registers.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/symbols.hpp"
#include "target/x86_64/vector_forms.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross::x86_64 {

namespace {

AssemblySymbolVisibility assembly_visibility(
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

std::string packed_lane_suffix(unsigned element_bits) {
    return element_bits == 8 ? "b" :
           element_bits == 16 ? "w" :
           element_bits == 32 ? "d" : "q";
}

std::string_view x87_arithmetic_mnemonic(machine::TargetOpcodeId opcode) {
    switch (decode_opcode(opcode)) {
    case Opcode::X87Add: return "faddp";
    case Opcode::X87Sub: return "fsubrp";
    case Opcode::X87Mul: return "fmulp";
    case Opcode::X87Div: return "fdivrp";
    case Opcode::X87Neg: return "fchs";
    default: return {};
    }
}

bool is_packed_arithmetic(machine::TargetOpcodeId opcode) {
    return opcode == Opcode::PackedAdd || opcode == Opcode::PackedSub ||
           opcode == Opcode::PackedMul || opcode == Opcode::PackedDiv ||
           opcode == Opcode::PackedFma || opcode == Opcode::PackedFma213 ||
           opcode == Opcode::PackedFma231 || opcode == Opcode::PackedAnd ||
           opcode == Opcode::PackedOr || opcode == Opcode::PackedXor ||
           opcode == Opcode::PackedShl || opcode == Opcode::PackedShrS ||
           opcode == Opcode::PackedShrU;
}

std::string packed_arithmetic_mnemonic(machine::TargetOpcodeId opcode,
                                      const VectorShape& shape, unsigned width,
                                      bool immediate) {
    if (shape.floating) {
        const auto root = opcode == Opcode::PackedAdd ? "add"
                        : opcode == Opcode::PackedSub ? "sub"
                        : opcode == Opcode::PackedMul ? "mul"
                        : opcode == Opcode::PackedDiv ? "div"
                        : opcode == Opcode::PackedFma231 ? "vfmadd231"
                        : opcode == Opcode::PackedFma213 ? "vfmadd213" : "vfmadd132";
        return std::string(root) + (shape.element_bits == 32 ? "ps" : "pd");
    }
    if (opcode == Opcode::PackedAdd || opcode == Opcode::PackedSub)
        return (opcode == Opcode::PackedAdd ? "padd" : "psub") + packed_lane_suffix(shape.element_bits);
    if (opcode == Opcode::PackedMul) return shape.element_bits == 16 ? "pmullw" : "pmulld";
    if (opcode == Opcode::PackedShl || opcode == Opcode::PackedShrS || opcode == Opcode::PackedShrU) {
        const auto root = opcode == Opcode::PackedShl ? "psll"
                        : opcode == Opcode::PackedShrS ? "psra" : "psrl";
        return std::string(root) + (immediate ? "" : "v") + packed_lane_suffix(shape.element_bits);
    }
    const auto root = opcode == Opcode::PackedAnd ? "pand" : opcode == Opcode::PackedOr ? "por" : "pxor";
    return std::string(root) + (width == 512 ? "d" : "");
}

} // namespace

bool safe_assembly_text(std::string_view text) {
    return std::all_of(text.begin(), text.end(), [](unsigned char ch) {
        return ch >= 0x20 && ch != 0x7f && ch != '"' && ch != '\\';
    });
}

char suffix(unsigned bits) {
    return bits <= 8 ? 'b' : bits <= 16 ? 'w' : bits <= 32 ? 'l' : 'q';
}

// -freorder-blocks-and-partition. Conditional branches and jumps reach
// the other part with rel32 forms.
void AssemblyEmitter::partition_functions() {
    if (!options_.reorder_blocks_and_partition || format_ != ObjectFormat::Elf) return;
    native::PartitionPolicy policy;
    policy.long_conditional_branches = true;
    policy.is_phi = phi_instruction;
    policy.emits_nothing = [](const machine::Instruction& instruction) {
        return instruction.opcode == Opcode::LifetimeStart || instruction.opcode == Opcode::LifetimeEnd ||
            instruction.opcode == Opcode::IntrinsicNoop;
    };
    for (auto& function : module_.functions) {
        active_ = function.target_override;
        if (!native::may_partition(function, hir_.function(function.source))) continue;
        policy.stays = [&](machine::BlockId block) {
            return std::ranges::any_of(function.labels, [&](const auto& label) {
                return label.block == block;
            });
        };
        (void)native::partition_cold_blocks(function, policy);
    }
}

mir::ManagedAssembly AssemblyEmitter::run() {
    mir::ManagedAssembly result;
    if (format_ == ObjectFormat::Unsupported &&
        !module_.functions.empty()) {
        diagnostics_.error(module_.functions.front().location,
                           "native x86-64 assembly is not implemented for "
                           "this object format");
        return result;
    }
    for (auto& function : module_.functions) {
        active_ = function.target_override;
        next_label_ = 0;
        const auto& entity = hir_.function(function.source);
        const bool split = !entity.section && native::own_section(entity, options_);
        const bool size = options_.optimize_for == OptimizationGoal::Size ||
                          options_.optimize_for == OptimizationGoal::MinimumSize;
        const bool share_vectors = size && options_.tree_slp_vectorize &&
            (!split || (format_ == ObjectFormat::Elf && options_.merge_constants));
        literal_pool_.prepare(function, entity, label_prefix(function),
                              split, !absolute_data_model(), share_vectors);
        emitted_tables_.clear();
        for (const auto id : function.layout)
            for (const auto& op : function.blocks[id.value].instructions)
                if (op.opcode == Opcode::LayoutTableAddress || op.opcode == Opcode::LayoutTableEntry ||
                    op.opcode == Opcode::LayoutJumpIndirect)
                    if (const auto* symbol = std::get_if<machine::SymbolOperand>(
                            &op.operands[op.opcode == Opcode::LayoutTableEntry]);
                        symbol && symbol->jump_table)
                        emitted_tables_.push_back(*symbol->jump_table);
        stack_usage_ = {};
        emit_function(function);
        const bool tables_in_code = entity.mergeable && format_ == ObjectFormat::MachO;
        if (tables_in_code) emit_jump_tables(function, true);
        const bool tables_in_pool = !tables_in_code && !emitted_tables_.empty();
        if (literal_pool_.emit(output_, format_, options_, diagnostics_, tables_in_pool) && tables_in_pool)
            emit_jump_tables(function, false);
        result.functions.push_back({function.source, output_.str(), stack_usage_,
                                    literal_pool_.uses_shared_literals(), endings_.take()});
        output_.str({});
    }
    return result;
}

// -g: where the variables are before each instruction, from the
// registers allocation assigned and the homes of the values without one.
void AssemblyEmitter::prepare_variable_locations(const machine::Function& function) {
    locations_.reset();
    if (!debug_ || !debug_->variables() || function.debug_states.empty() ||
        hir_.function(function.source).naked ||
        (function.frame.prologue_block && !cfi_))
        return;
    std::vector<bool> fused(function.virtual_registers.size());
    std::vector<std::optional<native::DebugLocation>> homes(function.virtual_registers.size());
    for (std::size_t value = 0; value < spill_homes_.size() && value < homes.size(); ++value) {
        if (spill_homes_[value] == std::numeric_limits<std::size_t>::max()) continue;
        const auto& home = function.stack_slots[spill_homes_[value]];
        if (home.elided || !home.frame_offset) continue;
        const auto [reg, offset] = frame_home(*home.frame_offset);
        homes[value] = native::DebugLocation{native::DebugLocation::Kind::Memory, reg, offset, false};
    }
    native::VariableLocations::Target target;
    target.is_phi = [](const machine::Instruction& instruction) {
        return instruction.opcode == Opcode::Phi || instruction.opcode == Opcode::Fphi ||
               instruction.opcode == Opcode::Vphi;
    };
    target.reg = [&function, fused](machine::Register value) -> std::optional<unsigned> {
        machine::PhysicalRegisterId physical{value.id};
        if (value.kind == machine::RegisterKind::Virtual) {
            if (value.id >= function.virtual_register_assignments.size() ||
                !function.virtual_register_assignments[value.id] || fused[value.id])
                return std::nullopt;
            physical = *function.virtual_register_assignments[value.id];
        }
        const auto* view = canonical_storage_view(physical);
        return view ? dwarf_register(view->storage_name) : std::nullopt;
    };
    target.home = [homes = std::move(homes), fused](machine::Register value)
        -> std::optional<native::DebugLocation> {
        if (value.kind != machine::RegisterKind::Virtual || value.id >= homes.size() ||
            fused[value.id])
            return std::nullopt;
        return homes[value.id];
    };
    target.splits = [](const machine::Instruction& call) { return call.live_across_call; };
    locations_.emplace(function, std::move(target));
}

void AssemblyEmitter::emit_location_move(const machine::Function& function, const machine::Instruction& value) {
    const auto& from = value.operands[0];
    const auto& to = value.operands[1];
    const auto reg = [](const machine::Operand& operand) -> const RegisterView* {
        if (const auto* register_operand = std::get_if<machine::RegisterOperand>(&operand))
            return canonical_storage_view({register_operand->value.id});
        return nullptr;
    };
    const auto mode = [](const machine::Operand& operand) {
        if (const auto* slot = std::get_if<machine::StackSlotOperand>(&operand)) return slot->mode;
        return std::get<machine::RegisterOperand>(operand).value.mode;
    };
    const auto* src = reg(from);
    const auto* dst = reg(to);
    const auto bits = src && dst ? mode(to).bits : mode(src ? to : from).bits;
    const bool sse = (src && src->register_class == RegisterClass::simd) ||
                     (dst && dst->register_class == RegisterClass::simd);
    const auto render = [&](const machine::Operand& operand, const RegisterView* view) {
        if (view)
            return view->register_class == RegisterClass::simd
                ? "%" + simd_register(*view, std::max<unsigned>(bits, 128))
                : register_name(view->storage_name, bits);
        const auto& slot = std::get<machine::StackSlotOperand>(operand);
        return memory(slot_offset(function, slot.slot) + slot.offset);
    };
    const std::string opcode = value.opcode == Opcode::PhiExchange ? "xchgq"
        : value.opcode == Opcode::PhiBits ? (bits == 64 ? "movq" : "movd")
        : value.opcode == Opcode::PackedMove ? vector_move_opcode(bits, [&] {
            if (src && dst) return true;
            const auto& slot = std::get<machine::StackSlotOperand>(src ? to : from);
            return function.stack_slots[slot.slot.value].alignment >= 16 && slot.offset % 16 == 0;
        }())
        : sse ? (src && dst ? "movaps" : bits == 64 ? "movsd" : "movss")
        : "mov" + std::string(1, suffix(bits));
    instruction(opcode, render(from, src) + ", " + render(to, dst));
}

// A shrink-wrapped exit that runs before the prologue has no frame.
void AssemblyEmitter::emit_frame_exit(const machine::Function& function) {
    // The teardown keeps what is in registers the function does not
    // restore, and the frame until it moves the stack pointer.
    native::DebugInfo::LocationState kept;
    if (locations_) {
        kept = locations_->leaving({emitting_block_}, emitting_index_,
            [&](unsigned reg) {
                return reg != 6 && reg != 7 &&
                       std::none_of(function.callee_saved_registers.begin(),
                                    function.callee_saved_registers.end(),
                                    [&](machine::PhysicalRegisterId saved) {
                                        const auto* view = canonical_storage_view(saved);
                                        return view && dwarf_register(view->storage_name) == reg;
                                    });
            });
        debug_->variable_locations(output_, kept);
    }
    for (const auto& instruction : function.frame.program->epilogue) {
        emit_frame_instruction(function, instruction);
        if (std::erase_if(kept, [](const auto& entry) {
                return entry.second.kind == native::DebugLocation::Kind::LocalSlot;
            })) debug_->variable_locations(output_, kept);
    }
    frame_active_ = false;
}

void AssemblyEmitter::emit_layout(const machine::Function& function, const machine::Instruction& value) {
    switch (decode_opcode(value.opcode)) {
    case Opcode::LayoutFrameExit:
        emit_frame_exit(function);
        break;
    case Opcode::LayoutLabel:
    case Opcode::LayoutJump:
    case Opcode::LayoutBranch: {
        const auto& target = value.operands.front();
        const auto label = std::holds_alternative<machine::BlockOperand>(target)
            ? block_label(function, std::get<machine::BlockOperand>(target).target)
            : label_prefix(function) + ".edge." +
                std::to_string(std::get<machine::ImmediateOperand>(target).value);
        if (value.opcode == Opcode::LayoutLabel) { endings_.barrier(); output_ << label << ":\n"; }
        else instruction(value.opcode == Opcode::LayoutJump ? "jmp" :
            "j" + std::string(flags_condition(value.condition_predicate)), label);
        break;
    }
    case Opcode::LayoutDispatch: {
        auto target = std::get<machine::BlockOperand>(value.operands.front()).target;
        for (bool more = true; more;) {
            const auto& part = block(function, target);
            for (const auto& op : part.instructions) {
                if (op.kind != machine::InstructionKind::Target || phi_instruction(op) ||
                    op.opcode == Opcode::LayoutAlign || op.opcode == Opcode::LayoutJump) continue;
                pending_location_ = op.location;
                pending_site_ = op.inline_site;
                emit_target(function, op);
            }
            more = part.instructions.back().kind == machine::InstructionKind::Branch;
            if (more) target = part.successors.front();
        }
        break;
    }
    case Opcode::LayoutJumpIndirect:
        if (const auto* symbol = std::get_if<machine::SymbolOperand>(&value.operands.front());
            symbol && symbol->jump_table) {
            const auto label = jump_table_label(function, *symbol->jump_table);
            const auto scale = std::get<machine::ImmediateOperand>(value.operands[2]).value;
            instruction("jmp", "*" + label + "(," + scalar_operand(function, value.operands[1]) +
                                "," + std::to_string(scale) + ")");
        } else if (value.may_load)
            instruction("jmp", "*" + scalar_address(function, value, value.operands.size() > 1 &&
                std::holds_alternative<machine::RegisterOperand>(value.operands[1]), true));
        else
            instruction("jmp", "*" + scalar_operand(function, value.operands.front()));
        break;
    case Opcode::LayoutReturn: {
        const auto* pop = value.operands.empty() ? nullptr
            : std::get_if<machine::ImmediateOperand>(&value.operands.back());
        if (const auto& abi = *abi_model(function.abi); abi.interrupt_return == InterruptReturn::Iretq) {
            if (abi.error_code) {
                instruction("addq", "$8, %rsp");
                if (cfi_) output_ << ".cfi_def_cfa_offset 0\n";
            }
            instruction("iretq");
        } else if (pop) instruction("retq", "$" + std::to_string(pop->value));
        else instruction("retq");
        break;
    }
    case Opcode::LayoutAlign:
    case Opcode::LayoutVexEncoding:
    case Opcode::LayoutStub:
        break; // Records consumed by the block and function printers.
    default:
        emit_call_encoding(function, value);
        break;
    }
}

// Selected SIMD operands are in assembly order. Indexed addresses
// remain separate frame/base, index, scale and displacement operands.
void AssemblyEmitter::emit_simd_form(const machine::Function& function, const machine::Instruction& value) {
    if (stack_move_bytes(function, value)) {
        const auto name = [&](std::size_t i) {
            const auto reg = std::get<machine::RegisterOperand>(value.operands[i]).value;
            return register_name(selected_view(function, reg)->storage_name, 64);
        };
        const auto* imm = std::get_if<machine::ImmediateOperand>(&value.operands[0]);
        instruction("pushq", imm ? "$" + std::to_string(static_cast<std::int64_t>(imm->value)) : name(0));
        const auto unwind = frame_cfi(function);
        if (cfi_ && cfi_state_.cfa_register == unwind.entry().cfa_register && !cfi_state_.anchor_home) {
            // Replayed unwind records describe the CFA directly.
            // The frame planner's running stack offset is unavailable here.
            const auto prior = cfi_state_;
            auto deeper = prior;
            deeper.cfa_offset += 8;
            unwind.transition(output_, cfi_state_, deeper);
            instruction("popq", name(1));
            unwind.transition(output_, cfi_state_, prior);
        } else {
            instruction("popq", name(1));
        }
        return;
    }
    enum class Layout { Plain, HighByte, Masked, FrameIndexed, Address, CompareAddress, X87Address, LeaIndexed, X87Binary, Condition, FloatBinary, VexFloatBinary };
    std::string_view mnemonic;
    Layout layout{};
    switch (decode_opcode(value.opcode)) {
#define SIMD_FORM(name, spelling, assembly, operands) \
    case Opcode::name: mnemonic = assembly; layout = Layout::operands; break;
#include "target/x86_64/simd_forms.def"
#undef SIMD_FORM
    default: return;
    }
    if (short_vector_moves()) {
        switch (decode_opcode(value.opcode)) {
        case Opcode::ScalarMovdqu:
        case Opcode::SimdMemoryMovdqu:
        case Opcode::SimdSwapMovdqu:
        case Opcode::VectorLiteralMovdqu: mnemonic = "movups"; break;
        case Opcode::SimdMovdqa: mnemonic = "movaps"; break;
        default: break;
        }
    }
    const auto render_register = [&](machine::Register reg) -> std::string {
        const auto* view = selected_view(function, reg);
        if (!view) {
            const auto st0 = find_register_view("st0")->storage_id;
            const auto k0 = find_register_view("k0")->storage_id;
            if (reg.id >= st0 && reg.id < st0 + 8U) {
                return "%st(" + std::to_string(reg.id - st0) + ")";
            }
            return "%k" + std::to_string(reg.id - k0);
        }
        if (view->register_class == RegisterClass::simd)
            return "%" + simd_register(*view, reg.mode.bits);
        if (view->register_class == RegisterClass::integer)
            return register_name(view->storage_name, reg.mode.bits);
        return "%" + std::string(view->name);
    };
    const auto reg = [&](std::size_t i) {
        return std::get<machine::RegisterOperand>(value.operands[i]).value;
    };
    const auto integer = [&](std::size_t i) {
        return std::get<machine::ImmediateOperand>(value.operands[i]).value;
    };
    const auto render = [&](const machine::Operand& operand) -> std::string {
        if (const auto* pool = std::get_if<machine::LiteralPoolOperand>(&operand))
            return literal_pool_.reference(*pool) + "(%rip)";
        if (const auto* literal = std::get_if<machine::ImmediateOperand>(&operand))
            return "$" + (literal->is_signed ? std::to_string(static_cast<std::int64_t>(literal->value))
                                             : std::to_string(literal->value));
        if (const auto* slot = std::get_if<machine::StackSlotOperand>(&operand))
            return memory(slot_offset(function, slot->slot) + slot->offset);
        if (const auto* symbol = std::get_if<machine::SymbolOperand>(&operand)) {
            if (symbol->relocation.value == static_cast<std::uint16_t>(AddressRelocation::Absolute))
                return "$" + symbol_with_addend(*symbol);
            return symbol->jump_table ? jump_table_label(function, *symbol->jump_table) + "(%rip)"
                                      : symbol_memory(*symbol);
        }
        if (const auto* label = std::get_if<machine::BlockOperand>(&operand))
            return block_label(function, label->target) + "(%rip)";
        if (const auto* stack = std::get_if<machine::AbiStackOperand>(&operand))
            return stack->area == machine::AbiStackArea::Incoming ? incoming_memory(stack->offset)
                                                                 : outgoing_memory(stack->offset);
        if (const auto* address = std::get_if<machine::FrameAddressOperand>(&operand)) {
            auto name = frame_memory(*address);
            if (value.opcode == Opcode::SimdTestb && address->offset == 0)
                name.erase(0, 1);
            return name;
        }
        return render_register(std::get<machine::RegisterOperand>(operand).value);
    };
    std::string operands;
    const auto append = [&](std::string arg) {
        if (!operands.empty()) operands += ", ";
        operands += arg;
    };
    using O = Opcode;
    if (layout == Layout::HighByte) {
        const auto* view = machine_register_view({static_cast<std::uint16_t>(integer(value.operands.size() - 1))});
        for (std::size_t i = 0; i + 1 < value.operands.size(); ++i) {
            const auto& operand = value.operands[i];
            const auto* byte = std::get_if<machine::RegisterOperand>(&operand);
            append(byte && byte->value.mode.bits == 8 ? "%" + std::string(view->name) : render(operand));
        }
    } else if (layout == Layout::Masked) {
        append(render_register(reg(0)));
        append(render_register(reg(1)) + " {" + render_register(reg(2)) + "} {z}");
    } else if (layout == Layout::FrameIndexed) {
        const std::size_t at = value.may_store ? 1 : 0;
        const auto& slot = std::get<machine::StackSlotOperand>(value.operands[at]);
        const auto* index = selected_view(function, reg(at + 1));
        const auto address = indexed_frame_memory(slot_offset(function, slot.slot) + slot.offset,
                                                  index->storage_name, static_cast<unsigned>(integer(at + 2)));
        if (at) {
            append(render_register(reg(0)));
            append(address);
        } else {
            append(address);
            append(render_register(reg(3)));
        }
    } else if (layout == Layout::Address || layout == Layout::CompareAddress || layout == Layout::X87Address) {
        const bool insert = value.opcode == O::SimdMemoryInsertPs || value.opcode == O::SimdMemoryInsertByte;
        const std::size_t at = insert ? 3 :
            value.opcode == O::SimdMemoryExtractPs ||
            value.opcode == O::SimdMaskStorePs || value.opcode == O::SimdMaskStorePd ? 2 : 1;
        const bool indexed = value.operands.size() == at + 4;
        std::string address;
        if (const auto* symbol = std::get_if<machine::SymbolOperand>(&value.operands[at])) {
            address = value.opcode == O::LayoutTableEntry
                ? jump_table_label(function, *symbol->jump_table) + "(," + render_register(reg(at + 1)) + ",4)"
                : indexed ? indexed_symbol(*symbol, render_register(reg(at + 1)), integer(at + 2))
                          : render(value.operands[at]);
        } else {
            const auto displacement = static_cast<std::int64_t>(integer(value.operands.size() - 1));
            address = ((indexed || layout == Layout::CompareAddress) && displacement == 0
                           ? std::string{} : std::to_string(displacement)) +
                      "(" + render_register(reg(at));
            if (indexed) {
                address += "," + render_register(reg(at + 1));
                const auto scale = integer(at + 2);
                if (scale != 1) address += "," + std::to_string(scale);
            }
            address += ")";
        }
        if (layout == Layout::X87Address) {
            append(std::move(address));
        } else if (insert) {
            append(render(value.operands[0]));
            append(std::move(address));
            append(render_register(reg(1)));
            append(render_register(reg(2)));
        } else if (value.may_store) {
            for (std::size_t i = 0; i < at; ++i) append(render(value.operands[i]));
            append(std::move(address));
        } else {
            append(std::move(address));
            append(render_register(reg(0)));
        }
    } else if (layout == Layout::LeaIndexed) {
        const auto displacement = static_cast<std::int64_t>(integer(3));
        const auto scale = integer(2);
        if (const auto* symbol = std::get_if<machine::SymbolOperand>(&value.operands.front()))
            append(indexed_symbol(*symbol, render_register(reg(1)), scale));
        else if (std::holds_alternative<machine::ImmediateOperand>(value.operands.front()))
            append("(," + render_register(reg(1)) + "," + std::to_string(scale) + ")");
        else append((displacement == 0 ? std::string{} : std::to_string(displacement)) +
               "(" + render_register(reg(0)) + "," + render_register(reg(1)) +
               (scale == 1 && value.opcode != Opcode::ScalarIndexedPointer ? "" : "," + std::to_string(scale)) + ")");
        append(render_register(reg(4)));
    } else if (layout == Layout::Plain && value.may_load && value.operands.size() >= 3 &&
               std::holds_alternative<machine::ImmediateOperand>(value.operands.back()) &&
               std::holds_alternative<machine::RegisterOperand>(value.operands[value.operands.size() - 2]) &&
               (std::holds_alternative<machine::FrameAddressOperand>(value.operands[value.operands.size() - 3]) ||
                std::holds_alternative<machine::SymbolOperand>(value.operands[value.operands.size() - 3]))) {
        const auto at = value.operands.size() - 3;
        if (at) append(render(value.operands.front()));
        const auto scale = integer(at + 2);
        const auto index = render_register(reg(at + 1));
        if (const auto* symbol = std::get_if<machine::SymbolOperand>(&value.operands[at])) {
            append(indexed_symbol(*symbol, index, scale));
        } else {
            const auto address = std::get<machine::FrameAddressOperand>(value.operands[at]);
            append((address.offset ? std::to_string(address.offset) : std::string{}) +
                   "(" + render_register(address.base) + "," + index +
                   (scale == 1 ? "" : "," + std::to_string(scale)) + ")");
        }
    } else if (layout == Layout::FloatBinary || layout == Layout::VexFloatBinary ||
               (value.operands.size() == 4 &&
                (std::holds_alternative<machine::FrameAddressOperand>(value.operands.front()) ||
                 std::holds_alternative<machine::SymbolOperand>(value.operands.front())))) {
        const auto& source = value.operands.front();
        const auto arity = layout == Layout::VexFloatBinary ? 3U : 2U;
        std::size_t count = 1;
        if (const auto* symbol = std::get_if<machine::SymbolOperand>(&source);
            symbol && value.operands.size() == arity + 2) {
            append(indexed_symbol(*symbol, render_register(reg(1)), integer(2)));
            count += 2;
        } else if (const auto* address = std::get_if<machine::FrameAddressOperand>(&source)) {
            auto name = (address->offset == 0 ? std::string{} : std::to_string(address->offset)) +
                        "(" + render_register(address->base);
            if (value.operands.size() == arity + 2) {
                name += "," + render_register(reg(1));
                if (integer(2) != 1) name += "," + std::to_string(integer(2));
                count += 2;
            }
            append(name + ")");
        } else {
            append(render(source));
        }
        for (std::size_t i = count; i < value.operands.size(); ++i) append(render(value.operands[i]));
    } else if (layout == Layout::X87Binary) {
        append(render_register(reg(0)));
        append("%st");
    } else {
        for (const auto& operand : value.operands) append(render(operand));
    }
    if (layout == Layout::Condition) {
        auto opcode = std::string(mnemonic) + std::string(flags_condition(value.condition_predicate));
        if (value.opcode == O::ScalarCmovl || value.opcode == O::ScalarCmovq)
            opcode += value.opcode == O::ScalarCmovl ? 'l' : 'q';
        instruction(opcode, operands);
    } else {
        instruction(mnemonic, operands);
    }
}

void AssemblyEmitter::emit_relocation(const machine::Function& function, const machine::Instruction& value) {
    const auto integer = [&](std::size_t i) {
        return std::get<machine::ImmediateOperand>(value.operands[i]).value;
    };
    const auto anchor = [&](unsigned id) { return label_prefix(function) + ".reloc." + std::to_string(id); };
    if (value.opcode == Opcode::RelocLabel) {
        endings_.barrier();
        output_ << anchor(static_cast<unsigned>(integer(0))) << ":\n";
        return;
    }
    const auto reg = [&](std::size_t index) {
        const auto operand = std::get<machine::RegisterOperand>(value.operands[index]).value;
        return register_name(canonical_storage_view({operand.id})->storage_name, operand.mode.bits);
    };
    const auto destination = reg(value.operands.size() - 1);
    if (value.opcode == Opcode::SegmentMovq || value.opcode == Opcode::SegmentAddq) {
        const auto segment = integer(0) == static_cast<unsigned>(ThreadSegment::Fs) ? "%fs:" : "%gs:";
        instruction(value.opcode == Opcode::SegmentMovq ? "movq" : "addq",
                    segment + std::to_string(integer(1)) + ", " + destination);
        return;
    }
    if (value.opcode == Opcode::RelocAnchorLea) {
        instruction("leaq", anchor(static_cast<unsigned>(integer(0))) + "(%rip), " + destination);
        return;
    }
    using R = AddressRelocation;
    const auto& symbol = std::get<machine::SymbolOperand>(value.operands.front());
    auto source = symbol_with_addend(symbol);
    switch (static_cast<R>(symbol.relocation.value)) {
    case R::None: break;
    case R::Rip:
    case R::GotBaseRip:
    case R::TlsIndexRip: source += "(%rip)"; break;
    case R::Absolute:
    case R::TlsIndexAbsolute: source = "$" + source; break;
    case R::GotPcRelative: source += "@GOTPCREL(%rip)"; break;
    case R::Got: source = "$" + source + "@GOT"; break;
    case R::GotOffset: source = "$" + source + "@GOTOFF"; break;
    case R::PltOffset: source = "$" + source + "@PLTOFF"; break;
    case R::ThreadOffset: source += "@TPOFF(" + reg(1) + ")"; break;
    case R::GotThreadOffset: source += "@GOTTPOFF(%rip)"; break;
    case R::SectionRelative: source += "@SECREL32(" + reg(1) + ")"; break;
    case R::GotBaseDelta: source = "$" + source + "-" + anchor(static_cast<unsigned>(integer(1))); break;
    }
    const auto mnemonic = value.opcode == Opcode::RelocLeaq ? "leaq" :
                          value.opcode == Opcode::RelocMovl ? "movl" :
                          value.opcode == Opcode::RelocMovq ? "movq" : "movabsq";
    instruction(mnemonic, source + ", " + destination);
}

void AssemblyEmitter::emit_target(const machine::Function& function,
                 const machine::Instruction& value) {
    const auto* previous = std::exchange(emitted_, &value);
    print_target(function, value);
    emitted_ = previous;
}

void AssemblyEmitter::print_target(const machine::Function& function,
                  const machine::Instruction& value) {
    if (value.opcode == Opcode::Builtin) return emit_builtin(function, value);
    if (value.opcode == Opcode::EntryJump)
        return instruction("jmp", operand_symbol(std::get<machine::SymbolOperand>(value.operands.front())));
    const auto selected = decode_opcode(value.opcode);
    if (selected >= Opcode::ScalarFoldedLoad && selected <= Opcode::ScalarFoldedXor) {
        static constexpr std::array mnemonics{"mov", "add", "sub", "imul", "and", "or", "xor"};
        const auto dest = std::get<machine::RegisterOperand>(value.operands.front()).value;
        const auto address_reg = [&](unsigned position) {
            const auto reg = std::get<machine::RegisterOperand>(value.operands[position]).value;
            return register_name(canonical_storage_view({reg.id})->storage_name, 64);
        };
        const auto number = [&](std::size_t position) {
            return std::get<machine::ImmediateOperand>(value.operands[position]).value;
        };
        const auto disp = static_cast<std::int64_t>(number(value.operands.size() - 1));
        const bool indexed = value.operands.size() == 5;
        std::string address;
        if (const auto* symbol = std::get_if<machine::SymbolOperand>(&value.operands[1])) {
            address = indexed ? indexed_symbol(*symbol, address_reg(2), number(3))
                              : symbol_memory(*symbol);
        } else {
            address = (disp == 0 ? std::string{} : std::to_string(disp)) + "(" + address_reg(1);
            if (indexed) {
                address += "," + address_reg(2);
                if (number(3) != 1) address += "," + std::to_string(number(3));
            }
            address += ")";
        }
        const auto mnemonic = mnemonics[static_cast<unsigned>(selected) -
                                         static_cast<unsigned>(Opcode::ScalarFoldedLoad)];
        instruction(std::string(mnemonic) + suffix(dest.mode.bits),
            address + ", " + register_name(canonical_storage_view({dest.id})->storage_name,
                                           dest.mode.bits));
        return;
    }
    if (selected == Opcode::TlsDescriptor) {
        auto operand = std::get<machine::SymbolOperand>(value.operands.front());
        const auto& object = hir_.object(*operand.object);
        if (native::needs_local_tls_alias(object, options_)) operand.name = native::local_tls_alias(object);
        const auto name = symbol_with_addend(operand);
        instruction("leaq", name + "@TLSDESC(%rip), %rax");
        output_ << "\t.reloc ., R_X86_64_TLSDESC_CALL, " << name << '\n';
        instruction("call", "*(%rax)");
        return;
    }
    if (selected >= Opcode::RelocLeaq && selected <= Opcode::SegmentAddq) {
        emit_relocation(function, value);
        return;
    }
    if (value.frame_effect) {
        emit_frame_program_instruction(value);
        return;
    }
    if (value.opcode == Opcode::FrameLabels || value.opcode == Opcode::FrameLabel ||
        value.opcode == Opcode::FrameJump) {
        const auto id = std::get<machine::ImmediateOperand>(value.operands.front()).value;
        if (value.opcode == Opcode::FrameLabels) {
            static constexpr std::array names{
                "frame.probe", "frame.final", "vla.overflow", "vla.probe",
                "vla.final", "vla.ready", "home.probe", "home.final",
            };
            static_assert(names.size() == static_cast<unsigned>(FrameLabel::Count));
            const auto count = id == static_cast<unsigned>(FrameLabel::VlaOverflow) ? 4 : 2;
            for (int index = 0; index < count; ++index)
                frame_labels_[id + static_cast<unsigned>(index)] =
                    private_label(function, names[id + static_cast<unsigned>(index)]);
        } else if (value.opcode == Opcode::FrameLabel) {
            endings_.barrier();
            output_ << frame_labels_[id] << ":\n";
        } else {
            const auto op = value.condition_predicate;
            instruction(op == Opcode::None ? "jmp" :
                op == Opcode::FrameCarry ? "jc" : "j" + condition_code(op), frame_labels_[id]);
        }
        return;
    }
    if (value.opcode == Opcode::LateLabel || value.opcode == Opcode::LateJump) {
        const auto id = std::get<machine::ImmediateOperand>(value.operands.front()).value;
        const auto label = label_prefix(function) + ".split." + std::to_string(id);
        if (value.opcode == Opcode::LateLabel) {
            // A jump inside the expansion can bypass part of the
            // suffix. Its target must still lead to the return.
            endings_.barrier();
            output_ << label << ":\n";
        } else
            instruction(value.condition_predicate == Opcode::None ? "jmp" :
                "j" + condition_code(value.condition_predicate), label);
        return;
    }
    if (selected >= Opcode::LayoutAlign && selected <= Opcode::TailIndirect) {
        emit_layout(function, value);
        return;
    }
    if (explicit_simd_form(value.opcode)) {
        emit_simd_form(function, value);
        return;
    }
    if (value.opcode == Opcode::SimdLiteralAnchor || value.opcode == Opcode::SimdSwapLiteralAnchor) return;
    if (const auto mnemonic = x87_arithmetic_mnemonic(value.opcode); !mnemonic.empty()) {
        instruction(mnemonic, value.opcode == Opcode::X87Neg ? "" : "%st, %st(1)");
        return;
    }
    if (value.opcode == Opcode::X87SlotLoad || value.opcode == Opcode::X87SlotStore) {
        if (value.opcode == Opcode::X87SlotLoad)
            load_x87_slot(function, std::get<machine::StackSlotOperand>(value.operands.front()));
        else
            store_x87_slot(function, std::get<machine::StackSlotOperand>(value.operands.back()));
        return;
    }
    if (is_packed_arithmetic(value.opcode)) {
        const auto reg = [&](machine::Register operand) {
            return "%" + simd_register(*selected_view(function, operand), operand.mode.bits);
        };
        const auto target = reg(value.defs.front());
        const bool immediate = !value.may_load && value.operands.size() == 2;
        const auto mnemonic = packed_arithmetic_mnemonic(value.opcode, vector_shape(value),
                                                           value.defs.front().mode.bits, immediate);
        if (value.opcode == Opcode::PackedFma || value.opcode == Opcode::PackedFma213 ||
            value.opcode == Opcode::PackedFma231) {
            instruction(mnemonic,
                reg(value.uses[2]) + ", " + reg(value.uses[1]) + ", " + target);
            return;
        }
        const auto right = [&] {
            if (value.may_load) {
                const auto number = [&](unsigned index) {
                    return std::get<machine::ImmediateOperand>(value.operands[index]).value;
                };
                if (const auto* stack = std::get_if<machine::AbiStackOperand>(&value.operands[0]))
                    return incoming_memory(stack->offset);
                if (value.uses.size() == 2)
                    return std::to_string(static_cast<std::int64_t>(number(1))) +
                        "(" + register_name(selected_view(function, value.uses[1])->storage_name, 64) + ")";
                const auto displacement = static_cast<std::int64_t>(number(3));
                const auto scale = number(2);
                return (displacement == 0 ? std::string{} : std::to_string(displacement)) +
                    "(" + register_name(selected_view(function, value.uses[1])->storage_name, 64) +
                    "," + register_name(selected_view(function, value.uses[2])->storage_name, 64) +
                    (scale == 1 ? ")" : "," + std::to_string(scale) + ")");
            }
            if (immediate)
                return "$" + std::to_string(std::get<machine::ImmediateOperand>(value.operands[0]).value);
            return reg(value.uses[1]);
        }();
        if (value.ties.empty())
            instruction("v" + mnemonic, right + ", " + reg(value.uses[0]) + ", " + target);
        else
            instruction(mnemonic, right + ", " + target);
        return;
    }
    if (value.opcode == Opcode::PackedZero || value.opcode == Opcode::PackedCopy ||
        value.opcode == Opcode::PackedIntCopy) {
        const auto target = value.defs.front();
        const auto width = target.mode.bits;
        const auto destination = simd_register(*selected_view(function, target), width);
        if (value.opcode == Opcode::PackedZero) {
            zero_vector_register(destination, width);
        } else {
            const auto source = simd_register(*selected_view(function, value.uses.front()), width);
            instruction(width != 128 ? vector_move_opcode(width)
                            : value.opcode == Opcode::PackedIntCopy && !short_vector_moves()
                                ? "movdqa" : "movaps",
                        "%" + source + ", %" + destination);
        }
        return;
    }
    if (value.opcode == Opcode::PhiMove || value.opcode == Opcode::PhiBits ||
        value.opcode == Opcode::PhiExchange ||
        value.opcode == Opcode::PackedMove) {
        emit_location_move(function, value);
        return;
    }
    if (value.opcode == Opcode::ScalarPointerLoad ||
        value.opcode == Opcode::ScalarPointerStore ||
        value.opcode == Opcode::ScalarIndexedLoad ||
        value.opcode == Opcode::ScalarIndexedStore ||
        value.opcode == Opcode::ScalarPointerLoadBE ||
        value.opcode == Opcode::ScalarPointerStoreBE ||
        value.opcode == Opcode::ScalarIndexedLoadBE ||
        value.opcode == Opcode::ScalarIndexedStoreBE) {
        emit_scalar_access(function, value);
        return;
    }
    if (value.opcode == Opcode::SpillSave || value.opcode == Opcode::SpillRestore ||
        value.opcode == Opcode::PackedSpill || value.opcode == Opcode::PackedReload) {
        emit_spill_transfer(function, value);
        return;
    }
    if (value.opcode == Opcode::DirectionClear || value.opcode == Opcode::StringCopy ||
        value.opcode == Opcode::StringFill) {
        instruction(value.opcode == Opcode::DirectionClear ? "cld"
            : value.opcode == Opcode::StringCopy ? "rep movsb" : "rep stosb");
        return;
    }
    const auto selected_operand = [&](const machine::Operand& operand, unsigned bits) {
        if (const auto* slot = std::get_if<machine::StackSlotOperand>(&operand))
            return memory(slot_offset(function, slot->slot) + slot->offset);
        const auto reg = std::get<machine::RegisterOperand>(operand).value;
        const auto* storage = reg.kind == machine::RegisterKind::Physical
            ? canonical_storage_view({reg.id}) : assigned_integer_register(function, reg);
        return register_name(storage->storage_name, bits);
    };
    if (const auto mnemonic = three_operand_shift(value.opcode); !mnemonic.empty()) {
        const auto target = value.defs.front();
        const auto bits = target.mode.bits;
        instruction(std::string(mnemonic) + suffix(bits),
            selected_operand(value.operands[1], bits) + ", " +
            selected_operand(value.operands[0], bits) + ", " +
            selected_operand(register_operand(target), bits));
        return;
    }
    if (!value.ties.empty() && !variable_shift(value.opcode).empty()) {
        const auto bits = value.defs.front().mode.bits;
        instruction(std::string(variable_shift(value.opcode)) + suffix(bits),
            selected_operand(value.operands[1], 8) + ", " +
            selected_operand(value.operands[0], bits));
        return;
    }
    if (fixed_arithmetic(value.opcode)) {
        const auto bits = value.defs.front().mode.bits;
        if (value.opcode == Opcode::DividendSign) {
            instruction(bits == 32 ? "cltd" : "cqto");
        } else if (value.opcode == Opcode::DividendZero) {
            const auto high = register_name("rdx", bits);
            instruction("xor" + std::string(1, suffix(bits)), high + ", " + high);
        } else {
            const auto opcode = value.opcode == Opcode::Divide ? "div"
                : value.opcode == Opcode::DivideSigned ? "idiv"
                : value.opcode == Opcode::Product ? "mul" : "imul";
            instruction(opcode + std::string(1, suffix(bits)),
                        selected_operand(value.operands.front(), bits));
        }
        return;
    }

    if (value.opcode == Opcode::AbiStackRewind) {
        const auto bytes = std::get<machine::ImmediateOperand>(value.operands.front()).value;
        instruction("leaq", "-" + std::to_string(bytes) + "(%rsp), %rsp");
    } else if (value.opcode == Opcode::Parameter ||
               value.opcode == Opcode::AggregateParameter) {
        diagnostics_.error(value.location, "x86-64 cannot select the parameter transport");
    } else if (value.opcode == Opcode::Vparameter) {
        diagnostics_.error(value.location, "x86-64 cannot select the parameter transport");
    } else if (value.opcode == Opcode::Fparameter) {
        diagnostics_.error(value.location, "x86-64 cannot select the parameter transport");
    } else if (value.opcode == Opcode::Phi ||
               value.opcode == Opcode::Fphi ||
               value.opcode == Opcode::Vphi ||
               value.opcode == Opcode::LifetimeStart ||
               value.opcode == Opcode::LifetimeEnd) {
        return;
    } else if (value.opcode == Opcode::AtomicCompilerFence) {
        return;
    } else if (value.opcode == Opcode::PatchField || value.opcode == Opcode::PatchFieldEnd ||
               value.opcode == Opcode::PatchFieldRead) {
        emit_patch_cell(value);
    } else if (value.opcode == Opcode::Nop) {
        instruction("nop");
    } else if (value.opcode == Opcode::IntrinsicNoop) {
        return;
    } else {
        diagnostics_.error(value.location, "unselected x86-64 operation '" +
            std::string(opcode_name(value.opcode)) + "'");
    }
}

void AssemblyEmitter::emit_block(const machine::Function& function, const machine::Block& value) {
    if (!value.instructions.empty() && value.instructions.front().opcode == Opcode::LayoutAlign) {
        const auto alignment = std::get<machine::ImmediateOperand>(
            value.instructions.front().operands.front()).value;
        output_ << ".p2align " << std::countr_zero(alignment) << '\n';
    }
    output_ << block_label(function, value.id) << ":\n";
    for (const auto& label : function.labels) {
        if (label.block == value.id) {
            const auto& entity = hir_.labels.at(label.label.value);
            output_ << hir::local_label_symbol(hir_, entity, assembly_local_prefix(format_)) << ":\n";
            if (!entity.is_global) continue;
            const auto symbol = assembly_symbol(entity.link_symbol);
            output_ << ".globl " << symbol << "\n";
            if (format_ == ObjectFormat::MachO) {
                output_ << ".alt_entry " << symbol << '\n';
            } else if (format_ == ObjectFormat::Elf) {
                output_ << ".type " << symbol << ",@function\n";
            } else if (format_ == ObjectFormat::Coff) {
                output_ << ".def " << symbol
                        << "; .scl 2; .type 32; .endef\n";
            }
            output_ << symbol << ":\n";
        }
    }
    endings_.block(value);
    frame_active_ = framed_[value.id.value];
    cfi_enter_block(function, value.id);
    if (function.frame.begins_at(value.id)) {
        if (!value.instructions.empty()) {
            pending_location_ = value.instructions.front().location;
            pending_site_ = value.instructions.front().inline_site;
        }
        if (locations_) debug_->variable_locations(output_, locations_->entering(value.id));
        for (const auto& instruction : function.frame.program->prologue) {
            emit_frame_instruction(function, instruction);
        }
    }
    // The copies of an edge have the position of its branch, but no
    // statement and no locations of their own.
    const bool stub = is_edge_stub(value);
    if (locations_ && stub) debug_->variable_locations(output_, {});
    for (std::size_t index = 0; index < value.instructions.size();
         ++index) {
        const auto& instruction_value = value.instructions[index];
        if (instruction_value.opcode == Opcode::LayoutAlign ||
            instruction_value.opcode == Opcode::LayoutVexEncoding ||
            instruction_value.opcode == Opcode::LayoutStub) continue;
        switch (instruction_value.kind) {
        case machine::InstructionKind::Branch:
        case machine::InstructionKind::ConditionalBranch:
        case machine::InstructionKind::IndirectBranch:
        case machine::InstructionKind::Return:
        case machine::InstructionKind::Unreachable:
        case machine::InstructionKind::Trap:
            continue; // CFG boundary, preceded by its selected code.
        default:
            break;
        }
        pending_location_ = instruction_value.location;
        if (stub || (locations_ && locations_->displaced(value.id, index))) pending_location_.moved = true;
        pending_site_ = instruction_value.inline_site;
        emitting_block_ = value.id.value;
        emitting_index_ = index;
        // A selected jump after LayoutFrameExit keeps the locations
        // left by teardown. The body's homes no longer exist.
        if (locations_ && !stub && (frame_active_ || !framed_[value.id.value])) {
            debug_->variable_locations(output_, locations_->before(value.id, index),
                                       &locations_->writing(value.id, index));
        }
        current_operation_ = instruction_value.opcode.empty()
            ? std::string("machine control")
            : std::string(opcode_name(instruction_value.opcode));
        switch (instruction_value.kind) {
        case machine::InstructionKind::Target:
            emit_target(function, instruction_value);
            break;
        case machine::InstructionKind::Call:
            if (locations_ && !instruction_value.tail_transfer)
                debug_->variable_locations(output_, locations_->during_call(value.id, index));
            // These selected instructions are part of the call boundary for debug.
            while (index + 1 < value.instructions.size()) {
                const auto& selected = value.instructions[index + 1];
                const auto op = decode_opcode(selected.opcode);
                if (op != Opcode::LayoutVzeroupper && op != Opcode::LayoutFrameExit &&
                    !(op >= Opcode::CallDirect && op <= Opcode::TailIndirect)) break;
                ++index;
                if (debug_ && instruction_value.tail_transfer &&
                    op >= Opcode::CallDirect && op <= Opcode::TailIndirect)
                    debug_->call_site(output_, instruction_value.debug_call, true);
                emit_target(function, selected);
                if (op >= Opcode::CallDirect && op <= Opcode::TailIndirect) {
                    if (debug_ && !instruction_value.tail_transfer)
                        debug_->call_site(output_, instruction_value.debug_call, false,
                            locations_ ? locations_->during_call(value.id, emitting_index_)
                                       : native::DebugInfo::LocationState{});
                    break;
                }
            }
            if (instruction_value.tail_transfer) return;
            break;
        case machine::InstructionKind::Branch:
        case machine::InstructionKind::ConditionalBranch:
        case machine::InstructionKind::IndirectBranch:
        case machine::InstructionKind::Return:
        case machine::InstructionKind::Unreachable:
        case machine::InstructionKind::Trap:
            break;
        case machine::InstructionKind::ImplicitDef:
        case machine::InstructionKind::Scratch:
            diagnostics_.error(instruction_value.location, "unmaterialized allocation scratch");
            break;
        case machine::InstructionKind::Copy:
            diagnostics_.error(instruction_value.location, "unselected x86-64 copy");
            break;
        }
    }
}

void AssemblyEmitter::index_storage(const machine::Function& function) {
    temps_.select(function, processor(), options_);
    std::uint32_t block_limit = 0;
    for (const auto& candidate : function.blocks) {
        block_limit = std::max(block_limit, candidate.id.value + 1);
    }
    blocks_by_id_.assign(block_limit, nullptr);
    for (const auto& candidate : function.blocks) {
        blocks_by_id_[candidate.id.value] = &candidate;
    }
    spill_homes_.assign(function.virtual_registers.size(),
                        std::numeric_limits<std::size_t>::max());
    for (std::size_t index = 0; index < function.stack_slots.size(); ++index) {
        const auto& owner = function.stack_slots[index].spill_for;
        if (owner && owner->value < spill_homes_.size() &&
            spill_homes_[owner->value] == std::numeric_limits<std::size_t>::max())
            spill_homes_[owner->value] = index;
    }
}

void AssemblyEmitter::emit_function(machine::Function& function) {
    active_function_ = &function;
    requested_staging_ = native::DenseSet(flags_storage.value + 1);
    if (!hir_.function(function.source).naked) {
        for (const auto name : {"rax", "rcx", "rdx", "r8", "r9", "r10", "r11",
                                "xmm0", "xmm1", "xmm2", "xmm3", "xmm4"}) {
            if (register_reserved(processor().target(), options_, *abi_model(function.abi), name))
                requested_staging_.insert(find_register_view(name)->storage_id);
        }
    }
    if (audit_writes_) {
        const auto identity = [](std::string_view name) -> std::optional<machine::PhysicalRegisterId> {
            if (name == "flags") return flags_storage;
            if (const auto* view = find_register_view(name)) return machine::PhysicalRegisterId{view->storage_id};
            return std::nullopt;
        };
        audit_reserved_ = native::build_register_file(
            processor().target(), options_, *abi_model(function.abi), identity).reserved;
    }
    check_vector_encoding_ = false;
    unsavable_vector_views_.fill(false);
    const auto available = processor().has_feature(Feature::Avx512f) ? 512U
                         : processor().has_feature(Feature::Avx) ? 256U : 128U;
    const auto& ranges = dynamic_plans_.preserved_ranges(hir_, function.source);
    if (!function.frame.elide_incoming_saves && abi_model(function.abi)->interrupt.empty()) {
        for (unsigned storage = 16; storage < 48; ++storage) {
            if (ranges[storage].begin < ranges[storage].end &&
                ranges[storage].end > available) {
                unsavable_vector_views_[storage] = true;
                check_vector_encoding_ = true;
            }
        }
    }
    index_storage(function);
    frame_active_ = true;
    const auto& entity = hir_.function(function.source);
    const auto& entry = block(function, function.entry);
    uses_wide_vectors_ = std::ranges::any_of(entry.instructions, [](const auto& value) {
        return value.opcode == Opcode::LayoutVexEncoding;
    });
    if (!safe_assembly_text(function.symbol) ||
        (entity.section && !safe_assembly_text(*entity.section))) {
        diagnostics_.error(function.location,
                           "native symbol or section cannot be represented "
                           "by the selected assembler");
        return;
    }
    const auto symbol = assembly_symbol(function.symbol);
    const auto patch_function = has_patch(function);
    const auto split_function = native::own_section(entity, options_);
    const auto section_prefix = [&]() -> std::string {
        if (format_ == ObjectFormat::Coff) {
            if (entity.temperature == hir::FunctionTemperature::Hot)
                return ".text$hot.";
            if (entity.temperature == hir::FunctionTemperature::Cold)
                return ".text$cold.";
            return ".text$";
        }
        if (entity.temperature == hir::FunctionTemperature::Hot)
            return ".text.hot.";
        if (entity.temperature == hir::FunctionTemperature::Cold)
            return ".text.unlikely.";
        return ".text.";
    };
    const auto section = entity.section
        ? *entity.section
        : patch_function
            ? std::string(format_ == ObjectFormat::Coff
                              ? ".text$cross.patch."
                              : ".text.cross.patch.") +
                  function.symbol
        : split_function
            ? section_prefix() + function.symbol
            : std::string(".text");
    const bool record_comdat = options_.unwind_records && !entity.naked && format_ == ObjectFormat::Coff;
    const auto group = entity.mergeable || record_comdat ? std::string_view(symbol) : std::string_view{};
    std::string section_error;
    const auto directive = assembly_section_directive(
        format_, {section, AssemblySectionKind::Code,
                  entity.section.has_value(),
                  entity.retain || hir_.retained_code_sections.contains(section),
                  group, false, 0, 0, record_comdat && !entity.mergeable},
        section_error, options_.section_group);
    if (!directive) {
        diagnostics_.error(function.location, section_error);
        return;
    }
    output_ << *directive << '\n';
    unsigned alignment_power = 4;
    if (options_.function_alignment != 0) {
        alignment_power = 0;
        for (auto alignment = options_.function_alignment;
             alignment > 1; alignment >>= 1U) {
            ++alignment_power;
        }
    } else if (optimizing_for_size(options_)) {
        alignment_power = 0;
    } else if (const auto preferred =
                   processor().function_alignment()) {
        // The -mtune CPU's alignment for speed.
        alignment_power =
            static_cast<unsigned>(std::countr_zero(*preferred));
    }
    alignment_power = std::max(
        alignment_power,
        static_cast<unsigned>(std::countr_zero(entity.minimum_alignment)));
    endings_.begin(function, entity, options_, 1U << alignment_power, 1U << 31, 5, "\tjmp\t", nullptr, 1);
    output_ << ".p2align " << alignment_power << "\n";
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
        output_ << *symbol_directives << '\n';
    }
    if (format_ == ObjectFormat::Elf) {
        output_ << ".type " << symbol << ",@function\n";
    } else if (format_ == ObjectFormat::Coff) {
        output_ << ".def " << symbol << "; .scl "
                << (entity.linkage == Linkage::Global ? "2" : "3")
                << "; .type 32; .endef\n";
    }
    output_ << symbol << ":\n";
    native::BlockProfile block_profile(format_ == ObjectFormat::Elf && !options_.profile_sample_use.empty(),
                                       true);
    const auto profile_label = assembly_local_prefix(format_) + "cross.x86." + hir::label_stem(entity) + ".profile";
    block_profile.begin(output_, profile_label);
    // Mach-O temporary block labels keep every CFI row in the function's atom.
    cfi_ = !entity.naked && describe_frame_with_cfi();
    const auto& program = *function.frame.program;
    cfi_state_ = cfi_body_ = frame_cfi(function).entry();
    for (const auto& inst : program.prologue)
        for (const auto& record : inst.frame_unwind)
            frame_cfi(function).replay(cfi_body_, record);
    records_.reset();
    if (options_.unwind_records && !entity.naked) {
        records_.emplace(*options_.unwind_records, format_, diagnostics_, function.location,
                         7, 16, unwind_register, -8);
        records_->begin(output_, native::unwind_label_prefix(format_, entity), cfi_body_, options_.asynchronous_unwind_tables);
    }

    if (debug_) {
        debug_->begin_function(function);
        debug_->parameter_layouts([&](const hir::Function& callee) -> std::optional<CallLayout> {
            if (const auto* plan = dynamic_plans_.find(callee.id)) return plan->call;
            if (manual_plans_.find(callee.id)) return {};
            auto layout = stable_function_layout(hir_, callee, processor());
            if (!layout) return {};
            return std::move(layout->call);
        }, [](const std::string& name) -> std::optional<unsigned> {
            if (const auto* view = find_register_view(name)) return dwarf_register(view->storage_name);
            return {};
        });
    }
    pending_location_ = function.location;
    pending_site_.reset();
    if (cfi_) output_ << ".cfi_startproc\n";
    if (cfi_ && !abi_model(function.abi)->interrupt.empty()) {
        const auto offset = abi_model(function.abi)->error_code ? 0 : -8;
        output_ << ".cfi_signal_frame\n.cfi_offset 16, " << offset
                << "\n.cfi_offset 7, " << offset + 24 << "\n.cfi_offset 49, " << offset + 16 << "\n";
    }
    const bool seh = !entity.naked && format_ == ObjectFormat::Coff && unwind_enabled() && !options_.unwind_records;
    if (seh) output_ << ".seh_proc " << symbol << "\n";
    emit_frame_unwind(program.entry_unwind);

    framed_ = machine::framed_blocks(function);
    frame_active_ = !function.frame.prologue_block;
    if (frame_active_) {
        for (const auto& inst : program.prologue)
            emit_frame_instruction(function, inst);
    }
    if (debug_) debug_->end_prologue();
    stack_usage_ = {program.addresses->stack_usage, program.addresses->dynamic};

    prepare_variable_locations(function);
    // The cold part (-freorder-blocks-and-partition) is a local function
    // of its own in .text.unlikely, with its own FDE.
    const auto cold_symbol = assembly_symbol(function.symbol + ".cold");
    bool cold_part = false;
    for (std::size_t index = 0; index < function.layout.size(); ++index) {
        const auto& current = block(function, function.layout[index]);
        if (current.cold && !cold_part) {
            block_profile.end(output_);
            if (locations_) debug_->variable_locations(output_, {});
            const auto cold_section = assembly_section_directive(
                format_, {native::own_section(entity, options_) ? ".text.unlikely." + function.symbol
                                              : std::string(".text.unlikely"),
                          AssemblySectionKind::Code, false, false, {}},
                section_error, options_.section_group);
            if (!cold_section) {
                diagnostics_.error(function.location, section_error);
                return;
            }
            if (cfi_) output_ << ".cfi_endproc\n";
            if (records_) records_->end(output_, symbol);
            if (debug_) debug_->split_function(output_, cold_symbol);
            output_ << ".size " << symbol << ", .-" << symbol << '\n' << *cold_section
                    << "\n.type " << cold_symbol << ",@function\n" << cold_symbol << ":\n";
            if (cfi_) {
                output_ << ".cfi_startproc\n";
                cfi_state_ = frame_cfi(function).entry();
                emit_frame_unwind(program.entry_unwind);
            }
            if (records_) records_->begin(output_, native::unwind_label_prefix(format_, entity) + ".cold", cfi_body_,
                                          options_.asynchronous_unwind_tables);
            block_profile.begin(output_, profile_label + ".cold");
            cold_part = true;
        }
        block_profile.block(block_label(function, current.id), current);
        emit_block(function, current);
    }
    if (locations_) debug_->variable_locations(output_, {});
    locations_.reset();
    if (cfi_) output_ << ".cfi_endproc\n";
    if (seh) output_ << ".seh_endproc\n";
    if (records_) records_->end(output_, cold_part ? cold_symbol : symbol);
    // Slot homes hold their variables in every block of a frame that is
    // set up at entry; those of a shrink-wrapped frame are given from
    // the CFA, which the call-frame information follows.
    if (debug_ && debug_->variables() &&
        (!function.frame.prologue_block || cfi_)) {
        if (function.frame.prologue_block)
            debug_->frame_base(7, function.frame.program->stack_size + 8U);
        for (std::uint32_t index = 0; index < function.stack_slots.size(); ++index) {
            const auto& slot = function.stack_slots[index];
            if (slot.kind != machine::StackSlotKind::Local) continue;
            if (slot.address_home) {
                const auto& home = function.stack_slots[slot.address_home->value];
                if (!home.elided && home.frame_offset) {
                    const auto [reg, offset] = frame_home(*home.frame_offset);
                    debug_->slot_home(index, slot.name, reg, offset, false, true);
                }
            } else if (slot.hard_register) {
                if (const auto* view = machine_register_view(*slot.hard_register);
                    view && dwarf_register(view->storage_name)) {
                    debug_->slot_home(index, slot.name,
                                      *dwarf_register(view->storage_name), 0, true);
                }
            } else if (!slot.elided && slot.frame_offset) {
                // A shared local holds others outside its lifetime.
                const auto [reg, offset] = frame_home(*slot.frame_offset);
                debug_->slot_home(index, slot.name, reg, offset, false, false, slot.frame_color.has_value());
            }
        }
        // A scalar parameter value without a register keeps its own home.
        for (const auto& instruction : block(function, function.entry).instructions) {
            if ((!instruction.source_parameter &&
                 instruction.opcode != Opcode::Parameter &&
                 instruction.opcode != Opcode::Fparameter &&
                 instruction.opcode != Opcode::Vparameter) ||
                instruction.parameter_byte_offset || instruction.defs.empty())
                continue;
            const auto value = instruction.defs.front();
            if (value.kind != machine::RegisterKind::Virtual ||
                value.id >= spill_homes_.size() ||
                spill_homes_[value.id] == std::numeric_limits<std::size_t>::max() ||
                (value.id < function.virtual_register_assignments.size() &&
                 function.virtual_register_assignments[value.id]))
                continue;
            const auto& home = function.stack_slots[spill_homes_[value.id]];
            if (home.elided || !home.frame_offset || home.frame_color) continue;
            const auto [reg, offset] = frame_home(*home.frame_offset);
            debug_->parameter_home(
                instruction.source_parameter
                    ? *instruction.source_parameter
                    : std::get<machine::ImmediateOperand>(instruction.operands.front()).value,
                reg, offset, instruction.parameter_address);
        }
    }
    if (debug_) output_ << debug_->end_function(function.source, symbol, cfi_) << ":\n";
    block_profile.end(output_);
    if (format_ == ObjectFormat::Elf) {
        const auto& part = cold_part ? cold_symbol : symbol;
        output_ << ".size " << part << ", .-" << part << "\n";
    } else if (options_.print_inlining || options_.measure_inline_sizes) {
        output_ << assembly_local_prefix(format_) << "cross.inline.end."
                << hir::label_stem(entity) << ":\n";
    }
    block_profile.emit(output_);
    if (entity.retain && format_ == ObjectFormat::Coff &&
        entity.linkage == Linkage::Global) {
        output_ << ".section .drectve\n.ascii \" -include:"
                << entity.link_symbol << "\"\n";
    } else if (entity.retain && format_ == ObjectFormat::MachO) {
        output_ << ".no_dead_strip " << symbol << '\n';
    }
}

} // namespace cross::x86_64
