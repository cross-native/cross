// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/shared_endings.hpp"
#include "backend/native/tls.hpp"
#include "backend/native/unwind_records.hpp"
#include "target/abi_lowering.hpp"
#include "target/assembly_format.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/assembly_emitter.hpp"
#include "target/x86_64/emission.hpp"
#include "target/x86_64/expansion_registers.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/frame.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/integer_forms.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/symbols.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

namespace {

// The VEX spelling of a 128-bit SSE instruction, with the same effect on
// the low 128 bits: an instruction that writes its whole destination keeps
// its operands, and one that merges into its destination names it twice.
std::optional<std::pair<std::string, std::string>> vex_spelling(
    std::string_view opcode, std::string_view operands) {
    static const std::unordered_set<std::string_view> whole{
        "movd", "movq", "movaps", "movapd", "movups", "movupd", "movdqa",
        "movdqu", "comiss", "comisd", "ucomiss", "ucomisd", "cvttss2si",
        "cvttss2sil", "cvttss2siq", "cvttsd2si", "cvttsd2sil", "cvttsd2siq",
        "cvtss2si", "cvtss2sil", "cvtss2siq", "cvtsd2si", "cvtsd2sil",
        "cvtsd2siq", "cvtdq2ps", "cvtps2dq", "cvttps2dq", "cvtdq2pd",
        "cvtps2pd", "cvtpd2ps", "sqrtps", "sqrtpd", "pshufd", "pshuflw",
        "pshufhw", "movmskps", "movmskpd", "pmovmskb", "ptest", "pextrb",
        "pextrw", "pextrd", "pextrq", "extractps", "movddup", "movshdup",
        "movsldup", "roundps", "roundpd"};
    static const std::unordered_set<std::string_view> merging{
        "xorps", "xorpd", "andps", "andpd", "andnps", "andnpd", "orps",
        "orpd", "pxor", "pand", "pandn", "por", "addss", "addsd", "subss",
        "subsd", "mulss", "mulsd", "divss", "divsd", "minss", "minsd",
        "maxss", "maxsd", "sqrtss", "sqrtsd", "addps", "addpd", "subps",
        "subpd", "mulps", "mulpd", "divps", "divpd", "minps", "minpd",
        "maxps", "maxpd", "cvtss2sd", "cvtsd2ss", "cvtsi2ss", "cvtsi2ssl",
        "cvtsi2ssq", "cvtsi2sd", "cvtsi2sdl", "cvtsi2sdq", "unpcklps",
        "unpcklpd", "unpckhps", "unpckhpd", "shufps", "shufpd", "punpcklbw",
        "punpcklwd", "punpckldq", "punpcklqdq", "punpckhbw", "punpckhwd",
        "punpckhdq", "punpckhqdq", "packsswb", "packssdw", "packuswb",
        "packusdw", "paddb", "paddw", "paddd", "paddq", "psubb", "psubw",
        "psubd", "psubq", "pmullw", "pmulhw", "pmulhuw", "pmulld", "pmuludq", "pmuldq", "pcmpeqb",
        "pcmpeqw", "pcmpeqd", "pcmpeqq", "pcmpgtb", "pcmpgtw", "pcmpgtd",
        "pcmpgtq", "psllw", "pslld", "psllq", "psrlw", "psrld", "psrlq",
        "psraw", "psrad", "pslldq", "psrldq", "pshufb", "insertps", "pinsrb",
        "pinsrw", "pinsrd", "pinsrq", "blendps", "blendpd", "pblendw",
        "blendvps", "blendvpd", "pblendvb", "roundss", "roundsd"};
    if (operands.find("%xmm") == std::string_view::npos) return std::nullopt;
    const bool memory = operands.find('(') != std::string_view::npos;
    const bool scalar_move = opcode == "movss" || opcode == "movsd";
    const bool comparison = opcode.size() >= 5 && opcode.starts_with("cmp") &&
                            (opcode.ends_with("ss") || opcode.ends_with("sd") ||
                             opcode.ends_with("ps") || opcode.ends_with("pd"));
    if (whole.contains(opcode) || (scalar_move && memory)) {
        return std::pair{"v" + std::string(opcode), std::string(operands)};
    }
    const auto last = operands.rfind(", ");
    if ((merging.contains(opcode) || scalar_move || comparison) &&
        last != std::string_view::npos) {
        return std::pair{"v" + std::string(opcode),
                         std::string(operands) + ", " +
                             std::string(operands.substr(last + 2))};
    }
    return std::nullopt;
}

} // namespace

std::string AssemblyEmitter::assembly_symbol(std::string_view link_name) const {
    return cross::assembly_symbol(format_, link_name);
}

// A symbol operand names a link symbol, or the assembler-local label of
// a label that is not global.
std::string AssemblyEmitter::operand_symbol(const machine::SymbolOperand& source) const {
    if (source.label && !hir_.labels.at(source.label->value).is_global) {
        return source.name;
    }
    return assembly_symbol(source.name);
}

std::string AssemblyEmitter::symbol_with_addend(
    const machine::SymbolOperand& source) const {
    auto result = operand_symbol(source);
    if (source.addend > 0) {
        result += '+' + std::to_string(source.addend);
    } else if (source.addend < 0) {
        result += std::to_string(source.addend);
    }
    return result;
}

// The displacement of a symbol's memory, which may be relative to the
// thread pointer in FS.
std::string AssemblyEmitter::symbol_displacement(const machine::SymbolOperand& symbol) const {
    auto text = symbol_with_addend(symbol);
    if (!thread_relative(symbol)) return text;
    return "%fs:" + text.insert(operand_symbol(symbol).size(), "@TPOFF");
}

std::string AssemblyEmitter::symbol_memory(const machine::SymbolOperand& symbol) const {
    if (symbol.object) {
        const auto& object = hir_.object(*symbol.object);
        if (object.fixed_address) return std::to_string(static_cast<std::int64_t>(*object.fixed_address) + symbol.addend);
    }
    if (initial_exec_memory(symbol))
        return "%fs:" + (symbol.addend ? std::to_string(symbol.addend) : std::string{}) +
            "(" + register_name(canonical_storage_view({temps_(fixed_gpr("r11", machine::i64)).id})->storage_name, 64) + ")";
    return symbol_displacement(symbol) + (thread_relative(symbol) ? "" : "(%rip)");
}

const hir::Object* AssemblyEmitter::symbol_object(
    const machine::SymbolOperand& source) const {
    if (source.object && source.object->value < hir_.objects.size()) {
        return &hir_.object(*source.object);
    }
    return nullptr;
}

bool AssemblyEmitter::thread_local_symbol(
    const machine::SymbolOperand& source) const {
    const auto* object = symbol_object(source);
    return object && object->is_thread_local;
}

bool AssemblyEmitter::externally_preemptible(const hir::Object& object) const {
    if (object.linkage == Linkage::Static ||
        options_.direct_external_data) {
        return false;
    }
    if (format_ != ObjectFormat::Elf &&
        format_ != ObjectFormat::MachO) {
        return false;
    }
    if (!object.definition) return true;
    if (object.linkage != Linkage::Global) return false;
    if (options_.pie) return false;
    return options_.semantic_interposition;
}

bool AssemblyEmitter::externally_preemptible(const hir::Function& function) const {
    if (format_ != ObjectFormat::Elf ||
        function.linkage == Linkage::Static) {
        return false;
    }
    if (!function.definition) return true;
    if (function.linkage != Linkage::Global) return false;
    if (options_.pie) return false;
    return options_.semantic_interposition;
}

bool AssemblyEmitter::global_requires_got(
    const machine::SymbolOperand& source) const {
    if (!options_.position_independent) return false;
    if (source.label && !hir_.labels.at(source.label->value).is_global) return false;
    if (source.function) {
        return externally_preemptible(hir_.function(*source.function));
    }
    const auto* object = symbol_object(source);
    return object && externally_preemptible(*object);
}

bool AssemblyEmitter::absolute_data_model() const {
    return options_.code_model == CodeModel::Medium ||
           options_.code_model == CodeModel::Large;
}

bool AssemblyEmitter::elf_large_pic_model() const {
    return options_.position_independent &&
           options_.code_model == CodeModel::Large &&
           format_ == ObjectFormat::Elf;
}

bool AssemblyEmitter::macho_large_pic_model() const {
    return options_.position_independent &&
           options_.code_model == CodeModel::Large &&
           format_ == ObjectFormat::MachO;
}

// Shrink-wrap placement keeps frame storage inside the framed region.
void AssemblyEmitter::require_frame() const {
    if (!frame_active_) {
        diagnostics_.error(
            active_function_ ? active_function_->location : SourceLocation{},
            "x86-64 code outside a shrink-wrapped frame uses frame storage");
    }
}

std::string AssemblyEmitter::frame_memory(machine::FrameAddressOperand address) const {
    const auto* view = canonical_storage_view({address.base.id});
    return std::to_string(address.offset) + "(" + register_name(view->storage_name, 64) + ")";
}

std::string AssemblyEmitter::memory(std::int32_t offset) const {
    require_frame();
    return frame_memory(local_address(*active_function_->frame.program, offset));
}

std::pair<unsigned, std::int64_t> AssemblyEmitter::frame_home(std::int32_t offset) const {
    const auto address = local_address(*active_function_->frame.program, offset);
    return {frame_dwarf_reg(address.base), address.offset};
}

std::string AssemblyEmitter::outgoing_memory(std::size_t offset) const {
    require_frame();
    return std::to_string(offset) + "(%rsp)";
}

std::string AssemblyEmitter::indexed_frame_memory(std::int32_t offset,
                                 std::string_view index,
                                 unsigned scale) const {
    require_frame();
    const auto base = active_function_->frame.program->addresses->local;
    const auto* view = canonical_storage_view({base.base.id});
    return std::to_string(static_cast<std::int64_t>(base.offset) + offset) +
           "(" + register_name(view->storage_name, 64) + ",%" +
           std::string(index) + "," + std::to_string(scale) + ")";
}

std::string AssemblyEmitter::incoming_memory(std::size_t caller_offset) const {
    // The caller's stack arguments begin just above the return
    // address. A sibling transfer can write them on a path that
    // never ran the prologue. RSP still points to the return PC.
    if (!frame_active_) return std::to_string(caller_offset + 8) + "(%rsp)";
    auto address = active_function_->frame.program->addresses->return_address;
    address.offset += static_cast<std::int32_t>(static_cast<std::uint32_t>(caller_offset) + 8U);
    return frame_memory(address);
}

std::string AssemblyEmitter::label_prefix(const machine::Function& function) const {
    return assembly_local_prefix(format_) + "cross.machine." + hir::label_stem(hir_.function(function.source));
}

bool AssemblyEmitter::is_edge_stub(const machine::Block& block) {
    return !block.instructions.empty() && block.instructions.front().opcode == Opcode::LayoutStub;
}

std::string AssemblyEmitter::block_label(const machine::Function& function,
                        machine::BlockId block) const {
    return label_prefix(function) +
        (is_edge_stub(function.blocks[block.value]) ? ".edge.stub." : ".") +
        std::to_string(block.value);
}

std::string AssemblyEmitter::jump_table_label(const machine::Function& function, std::uint32_t index) const {
    return label_prefix(function) + ".jump.table." + std::to_string(index);
}

std::string AssemblyEmitter::private_label(const machine::Function& function,
                          std::string_view purpose) {
    return label_prefix(function) + "." + std::string(purpose) + "." +
           std::to_string(next_label_++);
}

const machine::Block& AssemblyEmitter::block(const machine::Function&,
                            machine::BlockId id) const {
    return *blocks_by_id_[id.value];
}

bool AssemblyEmitter::resolves_tls_descriptor(const machine::Instruction& instruction) const {
    if (instruction.opcode == Opcode::TlsDescriptor) return true;
    if (format_ != ObjectFormat::Elf || instruction.operands.empty()) return false;
    const auto* symbol = std::get_if<machine::SymbolOperand>(&instruction.operands.front());
    return symbol && thread_local_symbol(*symbol) &&
           native::uses_tls_descriptor(native::elf_tls_model(*symbol_object(*symbol), options_));
}

bool AssemblyEmitter::has_calls(const machine::Function& function) const {
    for (const auto& candidate : function.blocks) {
        for (std::size_t index = 0; index < candidate.instructions.size(); ++index) {
            const auto& value = candidate.instructions[index];
            if ((value.kind == machine::InstructionKind::Call && !value.tail_transfer) ||
                resolves_tls_descriptor(value)) return true;
        }
    }
    return false;
}

bool AssemblyEmitter::automatic_interface_uses_stack(const hir::Function& entity) const {
    const auto signature = stable_function_layout(hir_, entity, processor());
    if (!signature) return true;
    const auto piece_uses_stack = [](const ValuePiece& piece) {
        return piece.location.kind == LocationKind::Stack;
    };
    for (const auto& argument : signature->call.arguments) {
        if (std::ranges::any_of(argument.pieces, piece_uses_stack) ||
            std::ranges::any_of(argument.shadows, piece_uses_stack)) return true;
    }
    return !signature->results.empty() &&
        std::ranges::any_of(signature->results.front().pieces, piece_uses_stack);
}

bool AssemblyEmitter::use_red_zone(const machine::Function& function,
                  const hir::Function& entity,
                  std::uint32_t span) const {
    if (!resolved_bool(options_, "m.red-zone") ||
        format_ == ObjectFormat::Coff || span == 0 || span > 128U ||
        function.frame.has_frame_pointer || has_dynamic_stack(function) ||
        has_calls(function) || entity.variadic ||
        manual_plans_.find(function.source) ||
        dynamic_plans_.find(function.source) ||
        automatic_interface_uses_stack(entity)) {
        return false;
    }
    return true;
}

std::uint32_t AssemblyEmitter::fixed_cfa_save_size(
    const machine::Function& function) const {
    std::uint32_t distance{};
    for (const auto& slot : function.stack_slots) {
        if (slot.kind != machine::StackSlotKind::CalleeSave ||
            !slot.frame_offset || *slot.frame_offset >= 0) {
            continue;
        }
        distance = std::max(
            distance,
            static_cast<std::uint32_t>(-*slot.frame_offset));
    }
    return align_up(distance, 16U);
}

bool AssemblyEmitter::has_patch(const machine::Function& function) const {
    for (const auto& candidate : function.blocks) {
        for (const auto& instruction : candidate.instructions) {
            if (instruction.patch) return true;
        }
    }
    return false;
}

std::int32_t AssemblyEmitter::slot_offset(const machine::Function& function,
                         machine::StackSlotId id) const {
    const auto& slot = function.stack_slots.at(id.value);
    if (!slot.frame_offset) {
        diagnostics_.error(function.location,
                           "machine instruction uses an elided stack slot");
        return 0;
    }
    return *slot.frame_offset;
}

const RegisterView* AssemblyEmitter::assigned_register(
    const machine::Function& function,
    machine::Register value,
    RegisterClass register_class) const {
    if (value.kind != machine::RegisterKind::Virtual ||
        value.id >= function.virtual_register_assignments.size()) {
        return nullptr;
    }
    const auto assignment =
        function.virtual_register_assignments[value.id];
    if (!assignment) return nullptr;
    const auto found = std::find_if(
        register_views().begin(), register_views().end(),
        [&](const RegisterView& view) {
            return view.storage_id == assignment->value &&
                   view.register_class == register_class &&
                   view.bits ==
                       (register_class == RegisterClass::integer
                            ? 64U : 128U) &&
                   view.bit_offset == 0;
        });
    return found == register_views().end() ? nullptr : &*found;
}

const RegisterView* AssemblyEmitter::assigned_integer_register(
    const machine::Function& function,
    machine::Register value) const {
    return assigned_register(function, value, RegisterClass::integer);
}

const RegisterView* AssemblyEmitter::assigned_simd_register(
    const machine::Function& function,
    machine::Register value) const {
    return assigned_register(function, value, RegisterClass::simd);
}

bool AssemblyEmitter::same_physical_assignment(const machine::Function& function,
                              machine::Register left,
                              machine::Register right) const {
    if (left.kind != machine::RegisterKind::Virtual ||
        right.kind != machine::RegisterKind::Virtual ||
        left.id >= function.virtual_register_assignments.size() ||
        right.id >= function.virtual_register_assignments.size()) {
        return false;
    }
    const auto lhs = function.virtual_register_assignments[left.id];
    const auto rhs = function.virtual_register_assignments[right.id];
    return lhs && rhs && *lhs == *rhs;
}

std::int32_t AssemblyEmitter::vreg_offset(const machine::Function& function,
                         machine::Register value) const {
    const auto* found = value.id < spill_homes_.size() &&
                                spill_homes_[value.id] < function.stack_slots.size()
        ? &function.stack_slots[spill_homes_[value.id]]
        : nullptr;
    if (!found || !found->frame_offset) {
        std::string allocation;
        if (value.id < function.virtual_register_classes.size()) {
            const auto kind = function.virtual_register_classes[value.id];
            allocation = kind == machine::VirtualRegisterClass::Integer
                ? "integer"
                : kind == machine::VirtualRegisterClass::Floating
                    ? "floating"
                    : kind == machine::VirtualRegisterClass::Vector
                        ? "vector"
                        : "memory";
        }
        if (value.id < function.virtual_register_assignments.size() &&
            function.virtual_register_assignments[value.id]) {
            if (const auto* view = canonical_storage_view(
                    *function.virtual_register_assignments[value.id])) {
                allocation += "=" + std::string(view->storage_name);
            }
        }
        diagnostics_.error(function.location,
                           "machine instruction requires the elided spill home for virtual register %v" +
                               std::to_string(value.id) +
                               (allocation.empty()
                                    ? std::string{}
                                    : " (" + allocation + ")") +
                               (current_operation_.empty()
                                    ? std::string{}
                                    : " while emitting '" +
                                          current_operation_ + "'"));
        return 0;
    }
    return *found->frame_offset;
}

std::optional<std::int32_t> AssemblyEmitter::named_slot_offset(
    const machine::Function& function, std::string_view name) const {
    const auto found = std::find_if(
        function.stack_slots.begin(), function.stack_slots.end(),
        [&](const machine::StackSlot& slot) {
            return slot.name == name;
        });
    if (found == function.stack_slots.end() || !found->frame_offset) {
        return std::nullopt;
    }
    return *found->frame_offset;
}

bool AssemblyEmitter::has_hard_registers(const machine::Function& function) {
    return std::ranges::any_of(function.stack_slots, [](const auto& slot) {
        return slot.hard_register.has_value();
    });
}

void AssemblyEmitter::verify_preserved_vector_encoding(std::string_view opcode,
                                      std::string_view operands) {
    if (!check_vector_encoding_ || !opcode.starts_with('v')) return;
    const auto check = [&](unsigned storage) {
        if (!unsavable_vector_views_[storage]) return;
        unsavable_vector_views_[storage] = false;
        const auto range = dynamic_plans_.preserved_ranges(
            hir_, active_function_->source)[storage];
        diagnostics_.error(pending_location_,
            "preserving register storage 'zmm" + std::to_string(storage - 16U) +
                "' across this vector encoding requires target feature '" +
                (range.end > 256 ? "avx512f" : "avx") + "'");
    };
    if (opcode == "vzeroupper" || opcode == "vzeroall") {
        for (unsigned storage = 16; storage < 32; ++storage) check(storage);
        return;
    }
    // At the assembly boundary, VEX/EVEX SIMD destinations write the
    // entire storage, including zeroed upper lanes. Flag-only tests have
    // no SIMD destination, even though their last operand is a register.
    if (opcode == "vptest" || opcode.starts_with("vtest") ||
        opcode.starts_with("vcomis") || opcode.starts_with("vucomis")) return;
    const auto comma = operands.rfind(", ");
    if (comma == std::string_view::npos) return;
    const auto destination = operands.substr(comma + 2);
    if (!destination.starts_with('%')) return;
    const auto* view = find_register_view(destination.substr(1));
    if (view && view->register_class == RegisterClass::simd) check(view->storage_id);
}

void AssemblyEmitter::check_staging(unsigned unit, std::string_view opcode) {
    if (requested_staging_.contains(unit) && emitted_ &&
        std::ranges::find(emitted_->abi_copy_endpoints, machine::PhysicalRegisterId{unit}) ==
            emitted_->abi_copy_endpoints.end()) {
        requested_staging_.erase(unit);
        const auto* view = canonical_storage_view({unit});
        const auto name = view->register_class == RegisterClass::simd
            ? "xmm" + std::to_string(view->encoding_number) : std::string(view->storage_name);
        diagnostics_.error(emitted_->location, "reserved register '" + name +
            "' is required by x86-64 instruction '" + std::string(opcode) + "'");
    }
}

void AssemblyEmitter::check_staging_operands(std::string_view opcode, std::string_view operands) {
    if (requested_staging_.count() == 0) return;
    bool quoted = false;
    for (std::size_t i = 0; i < operands.size(); ++i) {
        if (operands[i] == '"') quoted = !quoted;
        if (quoted || operands[i] != '%') continue;
        const auto start = i + 1;
        const auto end = operands.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789", start);
        const auto* view = find_register_view(operands.substr(start, end - start));
        if (view) check_staging(view->storage_id, opcode);
    }
}

void AssemblyEmitter::check_writes(std::string_view opcode, std::string_view operands,
                  std::string_view legacy_opcode) {
    if (!emitted_) return;
    // The AT&T destination is last, except for instructions with a
    // second output or only implicit outputs. Ignore registers inside
    // memory operands and decorators when finding the explicit outputs.
    auto mnemonic = opcode;
    for (const auto prefix : {"lock ", "rep ", "repe ", "repne "}) {
        if (mnemonic.starts_with(prefix)) {
            mnemonic.remove_prefix(std::string_view(prefix).size());
            break;
        }
    }
    std::vector<std::string_view> fields;
    unsigned parentheses = 0;
    std::size_t start = 0;
    bool quoted = false;
    for (std::size_t i = 0; i < operands.size(); ++i) {
        const auto c = operands[i];
        if (c == '"') quoted = !quoted;
        if (quoted) continue;
        if (c == '(') ++parentheses;
        if (c == ')') --parentheses;
        if (c == ',' && !parentheses) {
            fields.push_back(operands.substr(start, i - start));
            start = i + 1;
        }
    }
    if (!operands.empty()) fields.push_back(operands.substr(start));
    native::DenseSet actual(flags_storage.value + 1);
    const auto write = [&](std::string_view name) {
        if (name == "flags") actual.insert(flags_storage.value);
        else if (const auto* reg = find_register_view(name)) actual.insert(reg->storage_id);
    };
    const auto destination = [&](std::string_view field) {
        const auto begin = field.find_first_not_of(" \t");
        if (begin == field.npos || field[begin] != '%') return;
        field.remove_prefix(begin + 1);
        if (field.starts_with("st(")) return; // The ordered x87 stack is audited separately.
        write(field.substr(0, field.find_first_of(" {")));
    };
    const auto is = [&](std::initializer_list<std::string_view> names) {
        return std::ranges::find(names, mnemonic) != names.end();
    };
    const auto sized = [&](std::initializer_list<std::string_view> names) {
        return !mnemonic.empty() && std::string_view("bwlq").find(mnemonic.back()) != std::string_view::npos &&
            std::ranges::find(names, mnemonic.substr(0, mnemonic.size() - 1)) != names.end();
    };
    if (opcode.starts_with("rep ") || opcode.starts_with("repe ") || opcode.starts_with("repne ")) {
        write("rcx");
        write("rdi");
        if (sized({"movs", "cmps"})) write("rsi");
    } else if (sized({"mul", "imul", "div", "idiv"}) && fields.size() == 1) {
        write("rax");
        if (mnemonic.back() != 'b') write("rdx");
        write("flags");
    } else if (is({"cltd", "cqto", "cwd"})) {
        write("rdx");
    } else if (is({"cltq", "cwtl", "cbtw"})) {
        write("rax");
    } else if (sized({"xchg", "xadd", "cmpxchg"})) {
        if (mnemonic.starts_with("cmpxchg")) write("rax");
        else destination(fields.front());
        destination(fields.back());
        if (!mnemonic.starts_with("xchg")) write("flags");
    } else if (is({"cmpxchg8b", "cmpxchg16b"})) {
        write("rax"); write("rdx"); write("flags");
    } else if (is({"rdtsc", "rdtscp", "xgetbv", "cpuid"})) {
        write("rax"); write("rdx");
        if (is({"rdtscp", "cpuid"})) write("rcx");
        if (mnemonic == "cpuid") write("rbx");
    } else if (is({"lahf", "sahf", "cld", "std"}) ||
               sized({"cmp", "test", "bt"}) || mnemonic.starts_with("ktest") ||
               mnemonic.starts_with("kortest") || mnemonic.starts_with("ucomis") ||
               mnemonic.starts_with("comis") || mnemonic.starts_with("vucomis") ||
               mnemonic.starts_with("vcomis") || is({"ptest", "vptest", "vtestps", "vtestpd",
                                                    "fcomi", "fucomi", "fcomip", "fucomip"})) {
        write(mnemonic == "lahf" ? "rax" : "flags");
    } else if (mnemonic.starts_with('j') || is({"nop", "ud2", "int3", "pause",
                "lfence", "sfence", "mfence", "vzeroupper", "endbr64"})) {
        // Upper-vector and ordered-stack state have their own contracts.
    } else if (is({"call", "callq", "ret", "retq", "iretq", "pushq", "popq", "leave"})) {
        // The architectural stack update is handled by frame and call verification.
        if (mnemonic == "popq" && !fields.empty()) destination(fields.back());
        if (mnemonic == "leave") write("rbp");
    } else {
        const bool flags = sized({"add", "adc", "sub", "sbb", "cmp", "test", "inc", "dec", "neg",
                                  "and", "or", "xor", "sar", "shr", "shl", "sal", "ror", "rol",
                                  "rcr", "rcl", "shld", "shrd", "imul", "bsf", "bsr", "popcnt",
                                  "lzcnt", "tzcnt", "btc", "btr", "bts", "andn", "blsi", "blsr",
                                  "blsmsk", "bzhi"});
        const bool known = flags || sized({"mov", "lea", "not", "bswap", "sarx", "shrx", "shlx", "rorx"}) ||
            mnemonic.starts_with("mov") || mnemonic.starts_with("cmov") || mnemonic.starts_with("set") ||
            is({"vfmadd132ps", "vfmadd132pd", "vfmadd213ps", "vfmadd213pd",
                "vfmadd231ps", "vfmadd231pd", "vpshuflw",
                "vpsllvw", "vpsllvd", "vpsllvq", "vpsrlvw", "vpsrlvd", "vpsrlvq",
                "vpsraq", "vpsravw", "vpsravd", "vpsravq"}) ||
            audited_mnemonics_.contains(mnemonic) || audited_mnemonics_.contains(legacy_opcode);
        if (known) {
            if (flags) write("flags");
            if (!fields.empty()) destination(fields.back());
        } else if (audit_writes_) {
            diagnostics_.error(emitted_->location, "x86-64 write audit has no effects for '" +
                std::string(opcode) + "'");
        }
    }
    actual.each([&](std::size_t unit) {
        check_staging(static_cast<unsigned>(unit), opcode);
        if (!audit_writes_) return;
        const auto declares = [&](const auto& registers) {
            return std::ranges::any_of(registers, [&](auto reg) {
                return register_unit(*active_function_, reg) == unit;
            });
        };
        if (!audit_reserved_.contains(unit) && !declares(emitted_->defs) && !declares(emitted_->clobbers)) {
            const auto* view = canonical_storage_view({static_cast<std::uint32_t>(unit)});
            diagnostics_.error(emitted_->location, "x86-64 emission writes undeclared register " +
                std::string(view ? view->storage_name : "flags") + " in '" +
                std::string(opcode) + " " + std::string(operands) + "'");
        }
    });
}

void AssemblyEmitter::instruction(std::string_view opcode,
                 std::string_view operands) {
    if (records_) records_->instruction(output_, cfi_state_);
    if (unavailable_.contains(opcode) &&
        reported_unavailable_.insert(std::string(opcode)).second) {
        diagnostics_.error(pending_location_,
                           "this operation needs instruction '" +
                               std::string(opcode) + "', which CPU '" +
                               std::string(processor().cpu()) +
                               "' does not have");
    }
    if (debug_) debug_->row(output_, pending_location_, pending_site_);
    check_staging_operands(opcode, operands);
    const auto start = endings_.active() ? output_.tellp() : std::streampos{};
    // While a function's 256- or 512-bit registers are live, a legacy SSE
    // instruction merges with their upper halves (and on some cores
    // stalls), so such a function spells its SSE instructions with VEX.
    if (uses_wide_vectors_) {
        if (const auto vex = vex_spelling(opcode, operands)) {
            verify_preserved_vector_encoding(vex->first, vex->second);
            if (audit_writes_ || requested_staging_.count())
                check_writes(vex->first, vex->second, opcode);
            output_ << '\t' << vex->first << '\t' << vex->second << '\n';
            // Count this instruction even though it ends the candidate
            // suffix. A later return cannot stand for the entire body.
            if (endings_.active()) endings_.word(start, output_.tellp(), 0);
            if (debug_) debug_->instruction_end(output_);
            return;
        }
    }
    verify_preserved_vector_encoding(opcode, operands);
    if (audit_writes_ || requested_staging_.count()) check_writes(opcode, operands);
    output_ << '\t' << opcode;
    if (!operands.empty()) output_ << '\t' << operands;
    output_ << '\n';
    if (endings_.active()) {
        const bool transfer = opcode.starts_with("j") || opcode.starts_with("call") ||
            opcode.starts_with("loop") || opcode.starts_with(".") || opcode == "ud2";
        const bool single = opcode == "popq" || opcode == "pushq" || opcode == "leave" ||
                            opcode == "retq" || opcode == "nop";
        endings_.word(start, output_.tellp(), transfer ? 0 : single ? 1 : 2);
        if (opcode == "retq") endings_.finish();
    }
    if (debug_) debug_->instruction_end(output_);
}

void AssemblyEmitter::emit_integer_load(unsigned bits, const std::string& address,
                       std::string_view destination) {
    instruction(bits == 8 ? "movzbl" : bits == 16 ? "movzwl" :
                    "mov" + std::string(1, suffix(bits)),
                address + ", " + register_name(destination, std::max(32U, bits)));
}

std::string AssemblyEmitter::float_suffix(machine::Register value) const {
    return value.mode.bits == 32 ? "ss" : "sd";
}

void AssemblyEmitter::load_x87_slot(const machine::Function& function,
                   const machine::StackSlotOperand& source) {
    const auto offset = slot_offset(function, source.slot) + source.offset;
    instruction("fldt", memory(offset));
}

void AssemblyEmitter::store_x87_slot(const machine::Function& function,
                    const machine::StackSlotOperand& target) {
    const auto offset = slot_offset(function, target.slot) + target.offset;
    instruction("fstpt", memory(offset));
}

// Legacy MOVUPS and MOVAPS copy all 128 bits with the same alignment
// rules as MOVDQU and MOVDQA, saving their mandatory prefix. There is
// no saving when the instruction will receive a VEX prefix.
bool AssemblyEmitter::short_vector_moves() const {
    return optimizing_for_size(options_) && !uses_wide_vectors_ &&
           !unavailable_.contains("movups") && !unavailable_.contains("movaps");
}

// A floating copy between registers moves the whole register: MOVAPS
// is renamed away, while MOVSS or MOVSD would merge into, and so wait
// for, the destination's previous value.
std::string AssemblyEmitter::vector_move_opcode(unsigned width, bool aligned) const {
    if (width == 128 && aligned && !processor().has_feature(Feature::Avx)) return "movaps";
    if (width == 512) return "vmovdqu64";
    if (width == 256 || processor().has_feature(Feature::Avx)) return "vmovdqu";
    return short_vector_moves() ? "movups" : "movdqu";
}

void AssemblyEmitter::zero_vector_register(std::string_view reg_name,
                          unsigned width) {
    if (width == 512) {
        instruction("vpxord", "%" + std::string(reg_name) + ", %" +
                                  std::string(reg_name) + ", %" +
                                  std::string(reg_name));
    } else if (processor().has_feature(Feature::Avx)) {
        instruction("vxorps", "%" + std::string(reg_name) + ", %" +
                                  std::string(reg_name) + ", %" +
                                  std::string(reg_name));
    } else {
        instruction("pxor", "%" + std::string(reg_name) + ", %" +
                               std::string(reg_name));
    }
}

const RegisterView* AssemblyEmitter::selected_view(const machine::Function& function,
                                  machine::Register reg) const {
    const auto physical = reg.kind == machine::RegisterKind::Physical
        ? machine::PhysicalRegisterId{reg.id} : *function.virtual_register_assignments[reg.id];
    return canonical_storage_view(physical);
}

std::string AssemblyEmitter::scalar_operand(const machine::Function& function,
                           const machine::Operand& operand) const {
    if (const auto* slot = std::get_if<machine::StackSlotOperand>(&operand))
        return memory(slot_offset(function, slot->slot) + slot->offset);
    const auto reg = std::get<machine::RegisterOperand>(operand).value;
    const auto* view = selected_view(function, reg);
    if (view->register_class == RegisterClass::simd)
        return "%" + simd_register(*view, 128);
    return register_name(view->storage_name, reg.mode.bits);
}

std::string AssemblyEmitter::indexed_symbol(const machine::SymbolOperand& symbol, const std::string& index,
                           std::uint64_t scale) const {
    return symbol_displacement(symbol) +
        (scale == 1 ? "(" + index + ")" : "(," + index + "," + std::to_string(scale) + ")");
}

std::string AssemblyEmitter::scalar_address(const machine::Function& function,
                           const machine::Instruction& value, bool indexed, bool load) const {
    if (const auto* symbol = std::get_if<machine::SymbolOperand>(&value.operands.front())) {
        if (!indexed) return symbol_memory(*symbol);
        const auto scale = std::get<machine::ImmediateOperand>(value.operands[load ? 2 : 3]).value;
        return indexed_symbol(*symbol, scalar_operand(function, value.operands[1]), scale);
    }
    const auto base = selected_view(function, value.uses.front())->storage_name;
    const auto index = indexed ? selected_view(function, value.uses[1])->storage_name
                               : std::string_view{};
    const auto at = load ? 2u : 3u;
    const auto scale = indexed
        ? std::get<machine::ImmediateOperand>(value.operands[at]).value : 1u;
    const auto offset = pointer_displacement(value, indexed ? at + 1 : at - 1);
    auto address = (indexed && offset == 0 ? std::string{} : std::to_string(offset)) +
        "(%" + std::string(base);
    if (indexed) {
        address += ",%" + std::string(index);
        if (scale != 1) address += "," + std::to_string(scale);
    }
    address += ")";
    return address;
}

void AssemblyEmitter::emit_scalar_access(const machine::Function& function,
                        const machine::Instruction& value) {
    const auto opcode = value.opcode;
    const bool indexed = opcode == Opcode::ScalarIndexedLoad ||
        opcode == Opcode::ScalarIndexedStore || opcode == Opcode::ScalarIndexedLoadBE ||
        opcode == Opcode::ScalarIndexedStoreBE;
    const bool load = opcode == Opcode::ScalarPointerLoad ||
        opcode == Opcode::ScalarIndexedLoad || opcode == Opcode::ScalarPointerLoadBE ||
        opcode == Opcode::ScalarIndexedLoadBE;
    const bool swapped = opcode == Opcode::ScalarPointerLoadBE ||
        opcode == Opcode::ScalarIndexedLoadBE || opcode == Opcode::ScalarPointerStoreBE ||
        opcode == Opcode::ScalarIndexedStoreBE;
    const auto reg = load ? value.defs.front() : value.uses.back();
    const auto address = scalar_address(function, value, indexed, load);
    const auto storage = selected_view(function, reg)->storage_name;
    const auto name = register_name(storage, reg.mode.bits);
    const auto width = std::string(1, suffix(reg.mode.bits));
    if (swapped) {
        instruction("movbe" + width, load ? address + ", " + name : name + ", " + address);
    } else if (load) {
        emit_integer_load(reg.mode.bits, address, storage);
    } else {
        instruction("mov" + width, name + ", " + address);
    }
}

void AssemblyEmitter::emit_spill_transfer(const machine::Function& function,
                         const machine::Instruction& value) {
    const bool reload = value.opcode == Opcode::SpillRestore || value.opcode == Opcode::PackedReload;
    const auto reg = reload ? value.defs.front() : value.uses.front();
    const auto& slot = std::get<machine::StackSlotOperand>(value.operands.front());
    const auto address = memory(slot_offset(function, slot.slot) + slot.offset);
    const auto* view = selected_view(function, reg);
    std::string mnemonic;
    std::string operand;
    if (view->register_class == RegisterClass::integer) {
        mnemonic = "mov" + std::string(1, suffix(reg.mode.bits));
        operand = register_name(view->storage_name, reg.mode.bits);
    } else if (function.virtual_register_classes[
                   function.stack_slots[slot.slot.value].spill_for->value] ==
                   machine::VirtualRegisterClass::Vector) {
        const bool aligned = function.stack_slots[slot.slot.value].alignment >= 16 && slot.offset % 16 == 0;
        mnemonic = value.opcode == Opcode::PackedReload || value.opcode == Opcode::PackedSpill ||
                   (reg.mode.bits == 128 && aligned && !processor().has_feature(Feature::Avx))
            ? vector_move_opcode(reg.mode.bits, aligned) : simd_vector_move_opcode(reg.mode.bits);
        operand = "%" + simd_register(*view, reg.mode.bits);
    } else {
        mnemonic = "mov" + float_suffix(reg);
        operand = "%" + simd_register(*view, 128);
    }
    instruction(mnemonic, reload ? address + ", " + operand
                                 : operand + ", " + address);
}

std::string AssemblyEmitter::simd_register(const RegisterView& view,
                          unsigned value_bits) const {
    const auto prefix = value_bits == 512 ? "zmm"
                      : value_bits == 256 ? "ymm" : "xmm";
    return prefix +
           std::to_string(static_cast<unsigned>(view.storage_id) - 16U);
}

void AssemblyEmitter::emit_builtin(const machine::Function& function, const machine::Instruction& op) {
    const auto& form = *op.fixed_form->form;
    const auto& fields = op.fixed_form->fields;
    const auto& views = base_.target().registers;
    std::string operands;
    auto prefix = form.assembly_operand_prefix;
    auto next = op.operands.size();
    // The model lists destinations first. AT&T syntax reverses the list
    // and attaches a writemask and zeroing decorator to the destination.
    for (auto i = fields.size(); i-- > 0;) {
        if (form.assembly_mask_operand == i) continue;
        const auto& field = fields[i];
        const auto& spec = form.operands[i];
        if (!operands.empty()) operands += ", ";
        if (!prefix.empty() && (i == 0 || (field.reg && views[*field.reg].register_class != "integer"))) {
            operands += prefix;
            operands += ", ";
            prefix = {};
        }
        if (spec.assembly_indirect) operands += '*';
        if (field.memory) {
            if (field.displacement) operands += std::to_string(field.displacement);
            operands += "(%";
            operands += views[*field.reg].name;
            if (field.index)
                operands += ",%" + std::string(views[*field.index].name) + ',' + std::to_string(field.scale);
            operands += ')';
            if (form.assembly_broadcast_operand == i)
                operands += "{1to" + std::to_string(form.assembly_broadcast_count) + '}';
        } else if (field.reg) {
            if (views[*field.reg].register_class == "x87") {
                const auto n = find_register_view(views[*field.reg].name)->encoding_number;
                operands += n ? "%st(" + std::to_string(n) + ')' : "%st";
            } else {
                operands += '%';
                operands += views[*field.reg].name;
            }
        } else if (spec.allow_label) {
            operands += block_label(function, std::get<machine::BlockOperand>(op.operands[--next]).target);
        } else {
            const auto& imm = std::get<machine::ImmediateOperand>(op.operands[--next]);
            operands += '$';
            operands += imm.is_signed ? std::to_string(static_cast<std::int64_t>(imm.value)) : std::to_string(imm.value);
        }
    }
    if (form.assembly_mask_operand) {
        operands += " {%" + std::string(views[*fields[*form.assembly_mask_operand].reg].name) + '}';
        if (form.assembly_zeroing) operands += " {z}";
    }
    instruction(form.assembly_mnemonic, operands);
}

void AssemblyEmitter::emit_patch_cell(const machine::Instruction& value) {
    const auto end_label = [this](std::uint64_t identity) {
        return assembly_local_prefix(format_) + "cross.patch.value." + std::to_string(identity) + ".end";
    };
    if (value.opcode == Opcode::PatchFieldEnd) {
        endings_.barrier();
        output_ << end_label(std::get<machine::ImmediateOperand>(value.operands.front()).value) << ":\n";
        return;
    }
    const auto reg = value.defs.front();
    const auto bits = reg.mode.bits;
    const auto target = register_name(canonical_storage_view({reg.id})->storage_name, bits);
    if (value.opcode == Opcode::PatchFieldRead) {
        const auto identity = std::get<machine::ImmediateOperand>(value.operands.front()).value;
        instruction("mov" + std::string(1, suffix(bits)),
                    end_label(identity) + "-" + std::to_string(bits / 8U) + "(%rip), " + target);
    } else {
        const auto* symbol = std::get_if<machine::SymbolOperand>(&value.operands.front());
        const auto literal = symbol ? symbol_with_addend(*symbol) :
            std::to_string(std::get<machine::ImmediateOperand>(value.operands.front()).value);
        instruction(bits == 64 ? "movabsq" : "mov" + std::string(1, suffix(bits)),
                    "$" + literal + ", " + target);
    }
}

std::string AssemblyEmitter::condition_code(machine::TargetOpcodeId opcode) const {
    if (const auto code = flags_condition(opcode); !code.empty()) return std::string(code);
    if (opcode == Opcode::CmpEq) return "e";
    if (opcode == Opcode::CmpNe) return "ne";
    if (opcode == Opcode::CmpSlt) return "l";
    if (opcode == Opcode::CmpSle) return "le";
    if (opcode == Opcode::CmpSgt) return "g";
    if (opcode == Opcode::CmpSge) return "ge";
    if (opcode == Opcode::CmpUlt) return "b";
    if (opcode == Opcode::CmpUle) return "be";
    if (opcode == Opcode::CmpUgt) return "a";
    if (opcode == Opcode::CmpUge) return "ae";
    return {};
}

bool AssemblyEmitter::emitted_instruction_preserves_flags(
    const machine::Function& function,
    const machine::Instruction& value) const {
    if (defines_arithmetic_flags(value)) return false;
    if (fused_integer_add_outputs_.contains(&value) ||
        fused_integer_adds_.contains(&value)) {
        return true;
    }
    if (value.kind != machine::InstructionKind::Target || value.patch ||
        value.has_side_effects || value.may_store) {
        return false;
    }
    if (value.opcode == Opcode::Phi || value.opcode == Opcode::Fphi ||
        value.opcode == Opcode::Vphi ||
        value.opcode == Opcode::LifetimeStart ||
        value.opcode == Opcode::LifetimeEnd ||
        value.opcode == Opcode::Expect ||
        value.opcode == Opcode::StackAddress ||
        value.opcode == Opcode::LabelAddress) {
        return true;
    }
    if (value.opcode == Opcode::IndexedAddress) {
        return value.operands.size() == 4 ||
            scaled_by_lea(std::get<machine::ImmediateOperand>(value.operands[2]).value, options_, processor());
    }
    if (value.opcode == Opcode::GlobalAddress) {
        // The other forms add the thread pointer or the GOT's address.
        const auto* symbol = std::get_if<machine::SymbolOperand>(&value.operands.front());
        const auto kind = symbol ? select_symbol_address(*symbol, false) : SymbolAddress::ElfGot;
        return kind == SymbolAddress::Rip || kind == SymbolAddress::Absolute ||
            kind == SymbolAddress::GotRip || kind == SymbolAddress::MachOGot ||
            kind == SymbolAddress::ElfLocalExec;
    }
    if (options_.peephole2 && value.opcode == Opcode::MulImm &&
        value.defs.size() == 1 &&
        value.operands.size() >= 2) {
        const auto* immediate = std::get_if<machine::ImmediateOperand>(
            &value.operands[1]);
        const auto bits = value.defs.front().mode.bits;
        if (!immediate || immediate->high != 0 || bits < 32 ||
            bits > 64) {
            return false;
        }
        const auto factor = immediate->value &
            (bits == 64
                 ? std::numeric_limits<std::uint64_t>::max()
                 : (std::uint64_t{1} << bits) - 1U);
        return factor == 1 || factor == 3 || factor == 5 ||
            factor == 9;
    }
    if (options_.peephole2 && value.opcode == Opcode::Add &&
        value.uses.size() == 2 &&
        value.defs.size() == 1 &&
        (value.defs.front().mode.bits == 32 ||
         value.defs.front().mode.bits == 64)) {
        const auto* target =
            assigned_integer_register(function, value.defs.front());
        const auto* left =
            assigned_integer_register(function, value.uses[0]);
        const auto* right =
            assigned_integer_register(function, value.uses[1]);
        return target && left && right &&
            target->storage_name != left->storage_name &&
            target->storage_name != right->storage_name;
    }
    return false;
}

std::string AssemblyEmitter::simd_vector_move_opcode(unsigned bits) const {
    return bits == 512 ? "vmovdqu64" :
           bits == 256 ? "vmovdqu" : short_vector_moves() ? "movups" : "movdqu";
}

bool AssemblyEmitter::preserves_upper_vector_bits(
    std::optional<hir::FunctionId> direct,
    std::optional<hir::TypeId> signature) const {
    const auto& ranges = dynamic_plans_.preserved_ranges(hir_, direct, signature);
    for (const auto* view : canonical_register_views()) {
        // VZEROUPPER affects only registers 0-15.
        if (view->register_class != RegisterClass::simd ||
            view->storage_id >= 32) continue;
        const auto range = ranges[view->storage_id];
        if (range.end > 128 && range.begin < range.end) return true;
    }
    return false;
}

void AssemblyEmitter::emit_call_encoding(const machine::Function& function,
                        const machine::Instruction& value) {
    const auto& operand = value.operands.front();
    std::string target;
    if (const auto* symbol = std::get_if<machine::SymbolOperand>(&operand)) {
        target = assembly_symbol(symbol->name);
        if (value.opcode == Opcode::CallPlt || value.opcode == Opcode::TailPlt)
            target += "@PLT";
        else if (value.opcode == Opcode::CallGot || value.opcode == Opcode::TailGot)
            target = "*" + target + "@GOTPCREL(%rip)";
    } else {
        target = "*" + scalar_operand(function, operand);
    }
    const auto op = decode_opcode(value.opcode);
    instruction(op >= Opcode::TailDirect ? "jmp" : "call", target);
}

} // namespace cross::x86_64
