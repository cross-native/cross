// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/function_selector.hpp"

#include "backend/native/machine_transform.hpp"
#include "backend/native/preservation.hpp"
#include "backend/native/symbols.hpp"
#include "target/tail_transport.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_permutation.hpp"
#include "middle/naked.hpp"

#include <algorithm>
#include <bit>
#include <iterator>
#include <limits>
#include <ranges>
#include <span>

namespace cross::native {

using namespace interfaces;
using machine::Instruction;

machine::Operand register_operand(Register value) { return machine::RegisterOperand{value}; }

machine::Operand immediate_operand(std::uint64_t value, bool is_signed) {
    return machine::ImmediateOperand{value, 0, machine::i64, is_signed};
}

machine::Operand block_operand(std::uint32_t block) { return machine::BlockOperand{machine::BlockId{block}}; }

Register hard_register(std::uint32_t unit, unsigned bits) {
    return Register::physical_register({unit}, {static_cast<std::uint16_t>(bits)});
}

FunctionSelector::FunctionSelector(const hir::Module& module, const Subtarget& subtarget,
                                   const CompilerOptions& options, Diagnostics& diagnostics,
                                   const TargetFacts& facts)
    : hir_(module), subtarget_(subtarget), target_(subtarget.target()), options_(options),
      diagnostics_(diagnostics), facts_(facts), word_bits_(facts.word_bits),
      big_endian_(target_.data_layout.byte_order == ByteOrder::Big) {}

std::optional<SelectedFunction> FunctionSelector::select(const mir::ManagedFunction& source) {
    const auto errors = diagnostics_.errors();
    source_ = &source;
    track_tail_inputs_ = std::ranges::any_of(source.values, &mir::ManagedValue::must_tail);
    moves_stack_ = std::ranges::any_of(source.values, [](const auto& v) {
        return v.kind == mir::ValueKind::DynamicAlloca || v.kind == mir::ValueKind::DynamicStackRestore;
    });
    record_captures_ = mir::record_result_captures(source);
    auto& function = result_.function;
    const auto& entity = hir_.function(source.source);
    function.source = source.source;
    function.source_entry = source.entry;
    function.location = source.location;
    function.symbol = entity.link_symbol;
    function.abi = entity.abi;
    function.entry = {source.entry.value};
    function.frame.stack_alignment = facts_.stack_alignment;
    function.frame.outgoing_argument_alignment = facts_.stack_alignment;
    function.frame.has_frame_pointer = true;
    result_.returns = mir::has_reachable_return(source);
    abi_ = abi_model(entity.abi, target_);
    if (!abi_) {
        diagnostics_.error(source.location,
                           "the function's ABI has no " + std::string(facts_.name) + " model entry");
        return std::nullopt;
    }
    layout_ = classify_function(hir_, entity, subtarget_, *abi_, &parameter_outputs_);
    if (!layout_) {
        diagnostics_.error(source.location, "the " + std::string(facts_.name) + " ABI '" + abi_->canonical_name +
                                                "' cannot place this function's parameters and result");
        return std::nullopt;
    }
    result_.result_registers = result_registers();
    popped_bytes_ = !parameter_outputs_.empty() && hir::call_signature(hir_, entity.id, std::nullopt)->stack_cleanup == "callee"
        ? layout_->call.outgoing_area_size : 0;
    create_slots();
    if (!entity.naked) capture_result_addresses();
    else exit_registers_ = mir::naked_exit_registers(source, target_);
    if (diagnostics_.errors() != errors) return std::nullopt;
    create_registers();
    prepare_returned_cells();
    if (!entity.naked) machine::share_frame_slots(function, mir::slot_conflicts(source, hir_, options_.stack_reuse));
    if (!entity.naked && options_.peephole2 && options_.register_allocation) {
        accesses_.emplace(source, hir_, target_, nullptr,
                          machine::frame_slot_alias_roots(function, source.slots.size()));
    }
    prepare(entity);
    const auto goal = options_.optimize_for;
    compact_copies_ = word_copy_opcode().valid() && !entity.naked && options_.machine_combine &&
        options_.register_allocation && (goal == OptimizationGoal::Size || goal == OptimizationGoal::MinimumSize ||
                                         (goal == OptimizationGoal::Speed && word_copy_limit() != 0));
    if (compact_copies_ && !aggregates_.empty()) {
        // A second return can resume in the middle of a block with the
        // original arguments and locals. Keep separate snapshots there.
        fold_homes_ = std::ranges::none_of(source.values, [&](const auto& item) {
            return item.kind == mir::ValueKind::Call && item.callee && hir_.function(*item.callee).returns_twice();
        });
        if (fold_homes_) fold_record_homes();
    }
    DebugBindingSelection debug(hir_, target_, options_, source, function, result_addresses_.empty()
        ? std::optional<Register>{} : result_addresses_.front().first);
    debug_selection_ = debug.active() ? &debug : nullptr;
    for (const auto& block : source.blocks) lower_block(block);
    for (const auto id : forwarded_returns_) {
        auto& head = function.blocks[id.value];
        detach_return_edge(head, function.blocks[head.successors.front().value],
            [&](const auto& instruction) { return instruction.opcode == facts_.phi; });
    }
    debug_selection_ = nullptr;
    debug.finish(hir_, target_, [&](mir::ValueId id) -> std::optional<Register> {
        if (id.value >= registers_.size() || !registers_[id.value]) return std::nullopt;
        return *registers_[id.value];
    }, [&](unsigned parameter, std::uint64_t bytes) -> std::optional<Register> {
        const auto* piece = debug_entry_piece(&layout_->call, parameter, bytes);
        if (!piece) return {};
        const auto unit = facts_.unit(piece->location.reg);
        if (!unit) return {};
        return hard_register(*unit, piece->carrier_bits);
    }, [&](mir::ValueId id) {
        const bool divided = vector_parts_.contains(id.value) || wide_.contains(id.value) || four_words_.contains(id.value);
        return divided ? chunks(id) : std::vector<Register>{};
    });
    for (const auto& label : source.labels) function.labels.push_back({label.label, {label.block.value}});
    expose_indirect_phi_edges();
    complete();
    // Incoming registers are captured before any other entry code can
    // overwrite them.
    for (auto& block : function.blocks) {
        if (block.id != function.entry) continue;
        block.instructions.insert(block.instructions.begin(),
                                  std::make_move_iterator(entry_code_.begin()),
                                  std::make_move_iterator(entry_code_.end()));
        block.instructions.insert(block.instructions.begin(),
                                  std::make_move_iterator(captures_.begin()),
                                  std::make_move_iterator(captures_.end()));
        block_ = &block;
        save_variadic_registers(entity);
    }
    if (large_copies_) expand_record_copy_loops();
    drop_unused_records();
    find_argument_homes();
    if (diagnostics_.errors() != errors) return std::nullopt;
    return std::move(result_);
}

Address FunctionSelector::field_address(mir::ValueId base, std::int64_t offset, unsigned bytes, std::int64_t reach) {
    const auto& origin = value(through_casts(base));
    if (options_.combine_addresses && frame_address(origin) && offset >= 0 && holds_only_fields(*origin.slot)) {
        std::int64_t locals = 0;
        for (const auto& slot : result_.function.stack_slots) if (!slot.elided) locals += slot.size;
        if (locals <= reach) return advanced(Address::in_slot({origin.slot->value}), offset, bytes);
    }
    return advanced(Address::at(reg(base)), offset, bytes);
}

// Whether the address of a local serves nothing but accesses at constant
// offsets. Otherwise a register has it, and its fields are best reached from
// there as well: with some of its reads gone it would be the first to spill.
bool FunctionSelector::holds_only_fields(mir::SlotId slot) {
    using K = mir::ValueKind;
    if (field_slots_.empty()) {
        field_slots_.assign(source_->slots.size(), true);
        const auto held = [&](mir::ValueId id) {
            const auto& from = value(through_casts(id));
            if (frame_address(from)) field_slots_[from.slot->value] = false;
        };
        for (const auto& block : source_->blocks) {
            for (const auto id : block.values) {
                const auto& item = value(id);
                if (item.kind == K::Cast && through_casts(id) != id) continue;
                const bool field = item.kind == K::PointerLoad || item.kind == K::PointerStore ||
                    ((item.kind == K::IndexedLoad || item.kind == K::IndexedAddress) && constant_of(item.operands[1]));
                for (std::size_t index = field; index < item.operands.size(); ++index) held(item.operands[index]);
                for (const auto& argument : item.call_arguments) if (argument.value) held(*argument.value);
                for (const auto& edge : item.incoming) held(edge.value);
            }
            if (block.terminator.value) held(*block.terminator.value);
        }
    }
    return field_slots_[slot.value];
}

// A tail call writes its arguments over the function's own, and a record
// whose address the function takes can change through it.
void FunctionSelector::find_argument_homes() {
    auto& slots = result_.function.stack_slots;
    const auto& arguments = result_.incoming_arguments;
    if (arguments.empty()) return;
    std::vector<bool> exposed(slots.size());
    machine::for_each_instruction(result_.function, [&](const machine::Instruction& instruction) {
        if (instruction.may_load && !instruction.may_store) return;
        for (const auto& operand : instruction.operands)
            if (const auto* slot = std::get_if<machine::StackSlotOperand>(&operand)) exposed[slot->slot.value] = true;
    });
    for (const auto& [id, offset] : arguments) {
        slots[id.value].arrives = std::ranges::none_of(arguments, [&](const auto& other) {
            return exposed[other.first.value] && other.second < offset + slots[id.value].size &&
                offset < other.second + slots[other.first.value].size;
        });
    }
}

// A call in tail position leaves its record to the caller, and other calls
// deliver theirs in place. The home chosen before selection needs no frame.
void FunctionSelector::drop_unused_records() {
    auto& function = result_.function;
    std::vector<bool> used(function.stack_slots.size());
    for (const auto& block : function.blocks)
        for (const auto& instruction : block.instructions) {
            for (const auto& operand : instruction.operands)
                if (const auto* slot = std::get_if<machine::StackSlotOperand>(&operand)) used[slot->slot.value] = true;
            if (instruction.result_slot) used[instruction.result_slot->value] = true;
            if (instruction.parameter_slot) used[instruction.parameter_slot->value] = true;
        }
    for (const auto& [id, home] : aggregates_)
        if (home.value >= source_->slots.size() && !used[home.value]) function.stack_slots[home.value].elided = true;
    // A lane update can be the last reason a vector has a slot. Once
    // selected directly in its register it needs no frame allocation.
    if (options_.register_allocation)
        for (const auto& slot : source_->slots)
            if (is_vector(hir_, slot.type) && !used[slot.id.value] && !slot.physical_location &&
                !slot.is_volatile && !slot.address_taken)
                function.stack_slots[slot.id.value].elided = true;
}

Register FunctionSelector::reg(mir::ValueId id) {
    if (const auto found = vector_parts_.find(id.value);
        found != vector_parts_.end() && found->second.front().mode.bits < facts_.vector_bits) return found->second.front();
    if (id.value < registers_.size() && registers_[id.value]) return *registers_[id.value];
    diagnostics_.error(value(id).location,
                       std::string(facts_.name) + " selection met a value without a register");
    return new_register(word_bits_);
}

void FunctionSelector::copy(Register to, Register from) {
    Instruction result;
    result.kind = machine::InstructionKind::Copy;
    result.defs = {to};
    result.uses = {from};
    emit(std::move(result));
}

// --- Registers and instructions ---

Register FunctionSelector::new_register(unsigned bits,
                                        machine::VirtualRegisterClass kind) {
    auto& function = result_.function;
    const machine::VirtualRegisterId id{
        static_cast<std::uint32_t>(function.virtual_registers.size())};
    const machine::IntegerMode mode{static_cast<std::uint16_t>(bits)};
    function.virtual_registers.push_back(mode);
    function.virtual_register_classes.push_back(kind);
    function.virtual_register_assignments.push_back(std::nullopt);
    function.rematerialized_immediates.push_back(std::nullopt);
    return Register::virtual_register(id, mode);
}

Register FunctionSelector::new_floating(unsigned bits) {
    return new_register(bits, machine::VirtualRegisterClass::Floating);
}

bool FunctionSelector::floating_register(Register value) const {
    if (value.kind == machine::RegisterKind::Physical) return facts_.floating(value.id);
    return result_.function.virtual_register_classes[value.id] ==
           machine::VirtualRegisterClass::Floating;
}

Register FunctionSelector::general(Register from) {
    if (!floating_register(from)) return from;
    const auto to = new_register(from.mode.bits);
    move(to, from);
    return to;
}

std::vector<Register> FunctionSelector::split_bits(Register from) {
    if (!floating_register(from) || from.mode.bits <= word_bits_) return {general(from)};
    const auto low = new_register(word_bits_), high = new_register(word_bits_);
    split_pair(low, high, from);
    return big_endian_ ? std::vector{high, low} : std::vector{low, high};
}

Instruction FunctionSelector::target(machine::TargetOpcodeId opcode) const {
    Instruction result;
    result.kind = machine::InstructionKind::Target;
    result.opcode = opcode;
    result.location = location_;
    result.inline_site = site_;
    return result;
}

Instruction& FunctionSelector::emit(Instruction instruction) {
    instruction.location = location_;
    instruction.inline_site = site_;
    block_->instructions.push_back(std::move(instruction));
    return block_->instructions.back();
}

Instruction& FunctionSelector::define(machine::TargetOpcodeId opcode, Register to, std::initializer_list<Register> from,
                                      std::initializer_list<std::uint64_t> immediates) {
    auto result = target(opcode);
    for (const auto source : from) {
        result.operands.push_back(register_operand(source));
        if (!is_zero_register(source)) result.uses.push_back(source);
    }
    for (const auto immediate : immediates) result.operands.push_back(immediate_operand(immediate));
    result.defs.push_back(to);
    return emit(std::move(result));
}

Register FunctionSelector::compute(machine::TargetOpcodeId opcode, unsigned bits, std::initializer_list<Register> from,
                                   std::initializer_list<std::uint64_t> immediates) {
    const auto to = new_register(bits);
    define(opcode, to, from, immediates);
    return to;
}

Register FunctionSelector::compute_floating(machine::TargetOpcodeId opcode, unsigned bits, std::initializer_list<Register> from,
                                            std::initializer_list<std::uint64_t> immediates) {
    const auto to = new_floating(bits);
    define(opcode, to, from, immediates);
    return to;
}

Register FunctionSelector::shift_left(Register from, unsigned amount, unsigned bits) {
    const auto to = new_register(bits);
    shift(mir::BinaryOperation::ShiftLeft, to, from, amount);
    return to;
}

Register FunctionSelector::shift_right(Register from, unsigned amount, unsigned bits) {
    const auto to = new_register(bits);
    shift(mir::BinaryOperation::ShiftRightLogical, to, from, amount);
    return to;
}

Register FunctionSelector::either(Register left, Register right, unsigned bits) {
    const auto to = new_register(bits);
    bitwise(mir::BinaryOperation::BitOr, to, left, right);
    return to;
}

std::optional<std::uint64_t> FunctionSelector::constant_of(mir::ValueId id) const {
    const auto& source = value(id);
    if (source.kind == mir::ValueKind::ConstantInteger) return source.integer;
    if (source.kind != mir::ValueKind::Phi) return std::nullopt;
    // Without copy propagation phis can carry one constant around a loop.
    std::vector<mir::ValueId> phis{id};
    std::optional<std::uint64_t> result;
    for (std::size_t at = 0; at < phis.size(); ++at) {
        for (const auto& edge : value(phis[at]).incoming) {
            const auto& item = value(edge.value);
            if (item.kind == mir::ValueKind::ConstantInteger && result.value_or(item.integer) == item.integer)
                result = item.integer;
            else if (item.kind != mir::ValueKind::Phi || phis.size() == 8)
                return std::nullopt;
            else if (std::ranges::find(phis, edge.value) == phis.end())
                phis.push_back(edge.value);
        }
    }
    return result;
}

// --- Values and types ---

unsigned FunctionSelector::bits_of(mir::ValueId id) const { return type_bits(hir_, value(id).type); }

bool FunctionSelector::is_zero_register(Register value) const {
    return value.kind == machine::RegisterKind::Physical && value.id == facts_.zero_register;
}

Register FunctionSelector::constant(unsigned bits, std::uint64_t value) {
    const auto to = new_register(bits);
    constant(to, value);
    return to;
}

bool FunctionSelector::has_result(const mir::ManagedValue& item) const {
    if (is_void(hir_, item.type) || item.parameter_unused || item.register_record_result() ||
        item.kind == mir::ValueKind::RecordPieces ||
        (item.kind == mir::ValueKind::Parameter && item.slot)) return false;
    return item.kind != mir::ValueKind::LifetimeStart &&
           item.kind != mir::ValueKind::LifetimeEnd && item.kind != mir::ValueKind::Store &&
           item.kind != mir::ValueKind::PointerStore &&
           item.kind != mir::ValueKind::GlobalStore && item.kind != mir::ValueKind::VoidValue;
}

bool FunctionSelector::held(mir::ValueId id) const {
    return registers_[id.value].has_value() || wide_.contains(id.value) || four_words_.contains(id.value) ||
           vector_parts_.contains(id.value) ||
           aggregates_.contains(id.value);
}

std::uint64_t FunctionSelector::element_size(const mir::ManagedValue& pointer) const {
    const auto& type = hir_.type(pointer.type);
    // Pointer strides can exceed the size of an ABI transfer.
    return type.pointee ? hir::layout_size(hir_, *type.pointee, target_).value_or(0) : 0;
}

mir::ValueId FunctionSelector::through_casts(mir::ValueId id) const {
    while (value(id).kind == mir::ValueKind::Cast &&
           value(id).cast == mir::CastOperation::Reinterpret &&
           hir_.type(value(id).type).kind == hir::Type::Kind::Pointer &&
           hir_.type(value(value(id).operands.front()).type).kind ==
               hir::Type::Kind::Pointer) {
        id = value(id).operands.front();
    }
    return id;
}

unsigned FunctionSelector::access_alignment(const mir::ManagedValue& item, hir::TypeId type) const {
    if (item.slot) return result_.function.stack_slots[item.slot->value].alignment;
    const auto alignment = static_cast<unsigned>(hir::layout_alignment(hir_, type, target_).value_or(1));
    if (item.object) return std::max(alignment, hir_.object(*item.object).minimum_alignment);
    return item.memory_alignment != 0 ? item.memory_alignment : alignment;
}

void FunctionSelector::unsupported(SourceLocation location, std::string_view what) {
    if (!reported_.insert(std::string(what)).second) return;
    diagnostics_.error(location,
                       std::string(facts_.name) + " code generation does not yet support " + std::string(what));
}

// --- Uses ---

void FunctionSelector::count_uses() {
    uses_.assign(source_->values.size(), 0);
    const auto use = [&](mir::ValueId id) {
        if (id.value < uses_.size()) ++uses_[id.value];
    };
    for (const auto& item : source_->values) {
        // A naked builtin may depend on the incoming value of a register
        // it also clobbers. Never use it to materialize an encoded literal.
        if (item.kind == mir::ValueKind::MachineInstruction && hir_.function(source_->source).naked) {
            const auto& form = instruction_form(target_, item.instruction_form);
            std::size_t next = 0;
            for (std::size_t index = 0; index < form.operands.size(); ++index) {
                const auto& field = form.operands[index];
                if (item.zero_register_input(index) || field.role == InstructionOperandRole::Output) continue;
                if (field.allow_register || field.allow_memory) use(item.operands[next]);
                ++next;
            }
        } else {
            for (const auto operand : item.operands) use(operand);
        }
        for (const auto& argument : item.call_arguments) {
            if (argument.value) use(*argument.value);
        }
        for (const auto& incoming : item.incoming) use(incoming.value);
    }
    for (const auto& block : source_->blocks) {
        if (block.terminator.value && !naked_jump(block.terminator)) use(*block.terminator.value);
    }
}

std::optional<std::uint32_t> FunctionSelector::block_of(mir::ValueId id) {
    constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    if (value_blocks_.empty()) {
        value_blocks_.assign(source_->values.size(), none);
        for (const auto& block : source_->blocks) {
            for (const auto item : block.values) value_blocks_[item.value] = block.id.value;
        }
    }
    const auto block = value_blocks_[id.value];
    if (block == none) return std::nullopt;
    return block;
}

void FunctionSelector::find_fused_comparisons(bool word_zero_test) {
    fused_.clear();
    const auto fusable = [&](mir::ValueId condition, std::uint32_t block) {
        const auto& compare = value(condition);
        const bool zero = word_zero_test && compare.kind == mir::ValueKind::Unary &&
                          compare.unary == mir::UnaryOperation::IsZero &&
                          bits_of(compare.operands[0]) <= word_bits_ && !is_floating(hir_, value(compare.operands[0]).type);
        const bool binary = compare.kind == mir::ValueKind::Binary && mir::is_comparison(compare.binary) &&
                            compare.operands.size() == 2;
        return (zero || binary) && uses_[condition.value] == 1 && block_of(condition) == block &&
               compared_type(value(compare.operands[0]).type) &&
               !mir::traps_in_place(compare, *source_, hir_, options_.floating_environment);
    };
    for (const auto& block : source_->blocks) {
        for (const auto id : block.values) {
            const auto& item = value(id);
            if (options_.compare_select_fusion && item.kind == mir::ValueKind::Select &&
                !item.operands.empty() && fusable(item.operands[0], block.id.value)) {
                fused_.insert(item.operands[0].value);
            }
        }
        if (options_.compare_branch_fusion &&
            block.terminator.kind == mir::TerminatorKind::ConditionalBranch &&
            block.terminator.value && fusable(*block.terminator.value, block.id.value)) {
            fused_.insert(block.terminator.value->value);
        }
    }
}

void FunctionSelector::count_calls() {
    calls_.assign(source_->values.size(), 0);
    for (const auto& block : source_->blocks) {
        // A fused comparison counts those before its select or branch.
        std::uint32_t calls = 0;
        for (const auto id : block.values) {
            const auto& item = value(id);
            calls_[id.value] = calls;
            if (item.kind == mir::ValueKind::Select && fused_.contains(item.operands[0].value)) {
                calls_[item.operands[0].value] = calls;
            }
            if (item.kind == mir::ValueKind::Call) ++calls;
        }
        if (block.terminator.value && fused_.contains(block.terminator.value->value)) {
            calls_[block.terminator.value->value] = calls;
        }
    }
}

bool FunctionSelector::read_only_here(mir::ValueId id, const mir::ManagedValue& user) {
    return uses_[id.value] == 1 && registers_[id.value] && block_of(id) == block_of(user.id) &&
           calls_[id.value] == calls_[user.id.value] &&
           std::ranges::all_of(value(id).operands, [&](mir::ValueId operand) { return held(operand); });
}

bool FunctionSelector::binary_is(mir::ValueId id, mir::BinaryOperation operation) const {
    return value(id).kind == mir::ValueKind::Binary && value(id).binary == operation;
}

bool FunctionSelector::unary_is(mir::ValueId id, mir::UnaryOperation operation) const {
    return value(id).kind == mir::ValueKind::Unary && value(id).unary == operation;
}

std::pair<mir::ValueId, mir::ValueId> FunctionSelector::ordered_operands(const mir::ManagedValue& item) const {
    using mir::BinaryOperation;
    auto left = item.operands[0];
    auto right = item.operands[1];
    const bool commutative =
        item.binary == BinaryOperation::Add || item.binary == BinaryOperation::Multiply ||
        item.binary == BinaryOperation::BitAnd || item.binary == BinaryOperation::BitOr ||
        item.binary == BinaryOperation::BitXor;
    if (commutative && constant_of(left) && !constant_of(right)) std::swap(left, right);
    return {left, right};
}

// Select a narrow MIR load and its extension together, defining the
// wide register at the load. In particular a spill between them must
// preserve all the bits of the result. Leave target folds in place.
void FunctionSelector::find_extending_loads() {
    if (!options_.machine_combine || !options_.register_allocation) return;
    using K = mir::ValueKind;
    using C = mir::CastOperation;
    using O = CostedIntegerOperation;
    const auto price = [&](O op, unsigned width, bool sign) {
        const IntegerOperationCostQuery query{width, sign, {}, true};
        return options_.optimize_for == OptimizationGoal::Speed
            ? subtarget_.integer_operation_cost(op, query)
            : subtarget_.integer_operation_instructions(op, query);
    };
    for (const auto& cast : source_->values) {
        // Ordinary narrow loads already clear the upper bits. Only
        // change the register when selecting a different instruction.
        if (cast.kind != K::Cast || cast.cast != C::SignExtend || bits_of(cast.id) != 32 ||
            cast.rare->patch_sink || absorbed(cast.id) ||
            !registers_[cast.id.value] || vanishing_values_.contains(cast.id.value)) continue;
        const auto id = cast.operands.front();
        const auto& load = value(id);
        if (load.kind != K::Load && load.kind != K::GlobalLoad &&
            load.kind != K::IndexedLoad && load.kind != K::PointerLoad) continue;
        const auto width = bits_of(id);
        if ((width != 8 && width != 16) || absorbed(id) ||
            !registers_[id.value] || !is_general_scalar(hir_, load.type) ||
            load.is_volatile_access || load.partial_update_read || load.copy_out_read ||
            load.rare->patch_sink || access_alignment(load, load.type) < width / 8 ||
            (load.slot && hard_slots_.contains(load.slot->value)) ||
            cell_loads_.contains(id.value) || vanishing_values_.contains(id.value) ||
            (load.kind == K::PointerLoad && returned_channels_.contains(load.operands.front().value))) continue;
        // Other local readers can still take a narrow copy when the
        // load retains its signedness. Keep their original mode for
        // spills, comparisons and transport across calls.
        if (uses_[id.value] != 1 &&
            (!is_signed_integer(hir_, load.type) || block_of(id) != block_of(cast.id))) continue;
        const auto plain = price(O::Load, width, false);
        const auto read = price(O::Load, width, true);
        const auto extend = price(O::SignExtend, width, true);
        if (!plain || !read || !extend || *read >= *plain + *extend) continue;
        extending_loads_.emplace(id.value, cast.id);
        if (uses_[id.value] == 1) registers_[id.value] = registers_[cast.id.value];
    }
}

void FunctionSelector::scalar_load(const mir::ManagedValue& item, const Address& at, unsigned bytes) {
    const auto found = extending_loads_.find(item.id.value);
    if (found == extending_loads_.end()) return load(item, reg(item.id), at, bytes);
    load_bytes(reg(found->second), at, bytes, true, false, access_alignment(item, item.type));
    if (uses_[item.id.value] != 1) copy(reg(item.id), reg(found->second));
}

// --- Values ---

void FunctionSelector::lower_value(const mir::ManagedValue& item) {
    using mir::ValueKind;
    if (item.parameter_unused || item.kind == ValueKind::RecordPieces) return;
    if (item.kind == ValueKind::Cast && !extending_loads_.empty()) {
        const auto it = extending_loads_.find(item.operands.front().value);
        if (it != extending_loads_.end() && it->second == item.id) return;
    }
    if (item.slot) {
        if (const auto hard = hard_slots_.find(item.slot->value); hard != hard_slots_.end()) {
            if (item.kind == ValueKind::Load) {
                if (hard->second.id == facts_.stack_pointer) read_stack_pointer(reg(item.id));
                else move(reg(item.id), hard->second);
            }
            if (item.kind == ValueKind::Store) move(hard->second, reg(item.operands.front()));
            if (item.kind == ValueKind::SlotAddress)
                unsupported(item.location, "addresses of hard-bound registers");
            return;
        }
    }
    // A value of a type the backend cannot hold was reported where it
    // is defined.
    for (const auto operand : item.operands) {
        if (!held(operand)) return;
    }
    if (has_result(item) && !held(item.id)) return;
    if (item.kind == ValueKind::Atomic) {
        lower_atomic(item);
        return;
    }
    if (item.kind != ValueKind::Call && item.kind != ValueKind::Parameter) {
        const auto involves = [&](const auto& values) {
            return values.contains(item.id.value) ||
                   std::ranges::any_of(item.operands, [&](mir::ValueId id) { return values.contains(id.value); }) ||
                   std::ranges::any_of(item.incoming, [&](const mir::PhiIncoming& incoming) {
                       return values.contains(incoming.value.value);
                   });
        };
        if (involves(vector_parts_)) {
            lower_vector_parts(item);
            return;
        }
        if (involves(aggregates_)) {
            lower_aggregate(item);
            return;
        }
        if (involves(four_words_)) {
            lower_four_words(item);
            return;
        }
        if (involves(wide_)) {
            lower_wide(item);
            return;
        }
    }
    if (lower_combined(item)) return;
    if (options_.combine_addresses && !options_.position_independent &&
        (item.kind == ValueKind::IndexedAddress || item.kind == ValueKind::Cast ||
         item.kind == ValueKind::IndexedLoad)) {
        if (const auto path = mir::object_offset(*source_, hir_, subtarget_, item.id, uses_)) {
            if (item.kind == ValueKind::IndexedLoad) {
                const auto bytes = (bits_of(item.id) + 7U) / 8U;
                const auto address = object_address(path->object, path->bytes, bytes);
                scalar_load(item, address, bytes);
            } else {
                const auto& object = hir_.object(path->object);
                symbol_address(reg(item.id), {object.link_symbol, path->bytes, false, path->object}, {});
            }
            return;
        }
    }
    switch (item.kind) {
    case ValueKind::Undefined: emit(machine::implicit_def(reg(item.id), item.location)); return;
    case ValueKind::Parameter: lower_parameter(item); return;
    case ValueKind::ConstantInteger:
        if (uses_[item.id.value] == 0 && hir_.function(source_->source).naked) return;
        constant(reg(item.id), item.integer);
        return;
    case ValueKind::ConstantFloating:
        if (floating_register(reg(item.id))) floating_constant(reg(item.id), item.integer);
        else constant(reg(item.id), item.integer);
        return;
    case ValueKind::LabelAddress: lower_label_address(item); return;
    case ValueKind::FunctionAddress:
        if (uses_[item.id.value] == 0 && hir_.function(source_->source).naked) return;
        symbol_address(reg(item.id),
                       {hir_.function(*item.callee).link_symbol, 0, true, std::nullopt,
                        item.callee},
                       hir_.function(*item.callee).fixed_address);
        return;
    case ValueKind::GlobalAddress: {
        const auto& object = hir_.object(*item.object);
        if (object.is_thread_local) {
            thread_local_address(reg(item.id), *item.object);
        } else {
            symbol_address(reg(item.id), {object.link_symbol, 0, false, item.object},
                           object.fixed_address);
        }
        return;
    }
    case ValueKind::SlotAddress: {
        if (source_->slots[item.slot->value].result) return;
        auto instruction = target(facts_.stack_address);
        instruction.operands.push_back(
            machine::StackSlotOperand{{item.slot->value}, 0, machine::IntegerMode{word_bits_}});
        instruction.defs.push_back(reg(item.id));
        emit(std::move(instruction));
        return;
    }
    case ValueKind::IndexedAddress:
    case ValueKind::Unary:
    case ValueKind::Binary:
    case ValueKind::Cast:
    case ValueKind::Select:
    case ValueKind::Intrinsic: lower_operation(item); return;
    case ValueKind::Phi: {
        auto instruction = target(facts_.phi);
        for (const auto& incoming : item.incoming) {
            const auto source = reg(incoming.value);
            instruction.operands.push_back(block_operand(incoming.predecessor.value));
            instruction.operands.push_back(register_operand(source));
            instruction.uses.push_back(source);
        }
        instruction.defs.push_back(reg(item.id));
        emit(std::move(instruction));
        return;
    }
    case ValueKind::LifetimeStart:
    case ValueKind::LifetimeEnd:
    case ValueKind::RecordPieces:
    case ValueKind::RecordResultPiece:
    case ValueKind::VoidValue: return;
    case ValueKind::RecordFloatPair:
    case ValueKind::RecordFloatLane:
        unsupported(item.location, "packed floating record pieces");
        return;
    case ValueKind::Load: {
        // The copy-out of a returned cell reads what its call defined.
        if (const auto found = cell_loads_.find(item.id.value); found != cell_loads_.end()) {
            const auto output = cell_outputs_.find(found->second);
            if (output == cell_outputs_.end()) {
                diagnostics_.error(item.location,
                                   std::string(facts_.name) + " copy-out precedes the call that returns its cell");
                return;
            }
            copy(reg(item.id), output->second);
            return;
        }
        const auto bytes = (bits_of(item.id) + 7U) / 8U;
        scalar_load(item, Address::in_slot({item.slot->value}), bytes);
        return;
    }
    case ValueKind::Store:
        store_value(item, item.operands.front(), Address::in_slot({item.slot->value}));
        return;
    case ValueKind::PointerLoad: {
        // A returned `inout` cell's copy-in reads its initial value.
        if (const auto found = returned_channels_.find(item.operands.front().value);
            found != returned_channels_.end()) {
            copy(reg(item.id), cell_initials_.at(found->second));
            return;
        }
        const auto bytes = (bits_of(item.id) + 7U) / 8U;
        scalar_load(item, address_of(item.operands.front(), bytes), bytes);
        return;
    }
    case ValueKind::PointerStore: {
        const auto data = item.operands[1];
        store_value(item, data, store_address(item, (bits_of(data) + 7U) / 8U));
        return;
    }
    case ValueKind::IndexedLoad: {
        const auto bytes = (bits_of(item.id) + 7U) / 8U;
        // A vector's lanes start at an element of the pointer.
        const auto scale = is_vector(hir_, item.type) ? element_size(value(item.operands[0]))
                                                       : storage_size(hir_, item.type, target_);
        scalar_load(item, indexed_address(item.operands[0], item.operands[1], scale, bytes), bytes);
        return;
    }
    case ValueKind::GlobalLoad:
    case ValueKind::GlobalStore: {
        const bool loads = item.kind == ValueKind::GlobalLoad;
        const auto data = loads ? item.id : item.operands.front();
        const auto bytes = (bits_of(data) + 7U) / 8U;
        const auto address = object_address(*item.object, 0, bytes);
        if (loads) {
            scalar_load(item, address, bytes);
        } else {
            store_value(item, data, address);
        }
        return;
    }
    case ValueKind::Call: lower_call(item); return;
    case ValueKind::VariadicState: lower_variadic_state(item); return;
    case ValueKind::Splat:
    case ValueKind::ExtractElement:
    case ValueKind::InsertElement: unsupported(item.location, "this vector operation"); return;
    case ValueKind::ReturnAddress:
        capture_into(reg(item.id), facts_.link_register);
        return;
    case ValueKind::StackAddress: read_stack_pointer(reg(item.id)); return;
    case ValueKind::DynamicStackSave:
    case ValueKind::DynamicAlloca:
    case ValueKind::DynamicStackRestore: {
        auto instruction = target(item.kind == ValueKind::DynamicStackSave ? facts_.stack_save
            : item.kind == ValueKind::DynamicAlloca ? facts_.stack_allocate : facts_.stack_restore);
        if (item.kind != ValueKind::DynamicStackRestore) instruction.defs = {reg(item.id)};
        for (const auto operand : item.operands) {
            const auto input = reg(operand);
            instruction.uses.push_back(input);
            instruction.operands.push_back(register_operand(input));
        }
        instruction.has_side_effects = true;
        result_.function.frame.dynamic_stack = true;
        if (item.kind != ValueKind::DynamicStackSave) instruction.clobbers.push_back(hard_register(facts_.stack_pointer, word_bits_));
        if (item.kind == ValueKind::DynamicAlloca) {
            instruction.operands.push_back(immediate_operand(item.integer));
            instruction.operands.push_back(immediate_operand(item.integer_high));
            instruction.operands.push_back(immediate_operand(item.memory_alignment));
            // Stack allocation uses two general temporaries. Keep the
            // chosen pair on the pseudo so expansion sees the same units
            // as allocation, including any replacements for fixed GPRs.
            const auto file = register_file(*abi_);
            const auto gpr = *file.class_for(machine::VirtualRegisterClass::Integer, word_bits_);
            auto scratch = facts_.allocation_scratch;
            for (auto& unit : std::span(scratch).first(2)) {
                if (!file.reserved.contains(unit)) continue;
                const auto& order = file.classes[gpr].order;
                const auto free = std::ranges::find_if(order, [&](auto candidate) {
                    return file.available(candidate) &&
                        std::ranges::find(scratch, candidate.first) == scratch.end();
                });
                if (free == order.end()) {
                    diagnostics_.error(item.location, "no free temporary for dynamic stack allocation");
                    return;
                }
                unit = free->first;
            }
            for (const auto unit : scratch)
                instruction.clobbers.push_back(hard_register(unit, word_bits_));
        }
        emit(std::move(instruction));
        return;
    }
    case ValueKind::Atomic: return;
    case ValueKind::PatchValue: lower_patch(item); return;
    case ValueKind::MachineInstruction: lower_builtin(item); return;
    }
}

void FunctionSelector::lower_patch(const mir::ManagedValue& item) {
    const auto bits = bits_of(item.id);
    const auto address = new_register(word_bits_);
    machine::SymbolOperand cell{patch_cell_label(item.rare->patch_id), 0, false, {}};
    cell.patch_cell = item.rare->patch_id;
    symbol_address(address, std::move(cell), {});
    auto load = target(facts_.patch_load);
    load.operands = {register_operand(address), immediate_operand(item.integer)};
    if (item.rare->patch_initial_address) {
        const auto& initial = *item.rare->patch_initial_address;
        machine::SymbolOperand symbol;
        symbol.object = initial.object;
        symbol.function = initial.function;
        symbol.label = initial.label;
        symbol.is_function = initial.function.has_value() || initial.label.has_value();
        if (initial.object) symbol.name = hir_.object(*initial.object).link_symbol;
        else if (initial.function) symbol.name = hir_.function(*initial.function).link_symbol;
        else {
            const auto& label = hir_.labels.at(initial.label->value);
            symbol.name = label.is_global ? label.link_symbol : hir::local_label_symbol(hir_, label);
            symbol.function = label.owner;
        }
        symbol.addend = initial.addend;
        load.operands.back() = std::move(symbol);
    }
    load.defs = {reg(item.id)};
    load.uses = {address};
    load.patch = machine::PatchSite{item.rare->patch_id, bits, item.rare->patch_sink};
    load.may_load = true;
    load.has_side_effects = true;
    emit(std::move(load));
}

void FunctionSelector::lower_builtin(const mir::ManagedValue& item) {
    const auto& form = instruction_form(target_, item.instruction_form);
    auto instruction = target(facts_.builtin);
    instruction.operands.emplace_back(immediate_operand(item.instruction_form.value));
    const auto effects = [](const auto& resources, std::string_view name) {
        return std::ranges::find(resources, name) != resources.end();
    };
    instruction.may_load = effects(form.implicit_reads, "memory");
    instruction.may_store = effects(form.implicit_writes, "memory");
    instruction.has_side_effects = !mir::pure_instruction_form(form);
    std::size_t next = 0;
    for (std::size_t index = 0; index < form.operands.size(); ++index) {
        const auto& field = form.operands[index];
        if (item.zero_register_input(index)) {
            const auto zero = hard_register(*facts_.unit(field.zero_register), field.value_bits);
            instruction.operands.emplace_back(register_operand(zero));
            continue;
        }
        if (field.allow_register && field.role != InstructionOperandRole::Input) {
            const auto output = reg(item.id);
            instruction.operands.emplace_back(register_operand(output));
            instruction.defs.push_back(output);
            if (field.role == InstructionOperandRole::Output) continue;
            instruction.ties.push_back({0, static_cast<std::uint16_t>(instruction.uses.size())});
            instruction.uses.push_back(reg(item.operands[next++]));
            continue;
        }
        const auto input = item.operands[next++];
        if (field.allow_register || field.allow_memory) {
            const auto source = reg(input);
            instruction.operands.emplace_back(register_operand(source));
            instruction.uses.push_back(source);
        } else if (field.symbolic_label) {
            const auto& label = hir_.labels.at(value(input).label->value);
            instruction.operands.emplace_back(machine::SymbolOperand{
                hir::local_label_symbol(hir_, label), 0, true, std::nullopt, label.owner, label.id});
        } else {
            instruction.operands.emplace_back(immediate_operand(value(input).integer));
        }
    }
    for (const auto name : form.implicit_reads) {
        if (const auto unit = facts_.unit(name)) instruction.uses.push_back(hard_register(*unit, word_bits_));
    }
    for (const auto name : form.implicit_writes) {
        if (const auto unit = facts_.unit(name)) {
            const auto effect = hard_register(*unit, word_bits_);
            // A status register that the instruction reads and updates
            // is a fixed result. A clobber must be disjoint from inputs.
            if (std::ranges::find(instruction.uses, effect) != instruction.uses.end())
                instruction.defs.push_back(effect);
            else instruction.clobbers.push_back(effect);
        }
    }
    if (form.control == InstructionControlEffect::RawReturn) {
        const auto& entity = hir_.function(source_->source);
        for (const auto& parameter : entity.parameters) {
            if (parameter.mode == ParameterMode::In) continue;
            if (const auto location = manual_register(parameter.physical_location))
                instruction.uses.push_back(hard_register(*facts_.unit(*location), type_bits(hir_, parameter.type)));
        }
        for (const auto& result : layout_->results)
            if (!result.indirect)
                for (const auto& piece : result.pieces)
                    if (piece.location.kind == LocationKind::Register)
                        instruction.uses.push_back(hard_register(*facts_.unit(piece.location.reg), piece.value_bits));
    }
    emit(std::move(instruction));
}

void FunctionSelector::read_stack_pointer(Register to) {
    auto read = target(facts_.read_stack_pointer);
    read.defs = {to};
    read.uses = {hard_register(facts_.stack_pointer, word_bits_)};
    read.has_side_effects = true;
    emit(std::move(read));
}

// At a legalized join, a zero extension only supplies the low half,
// and a shift by a half width only supplies the destination half.
static bool empty_half(const mir::ManagedFunction& function, const hir::Module& hir, mir::ValueId id,
                       bool upper, unsigned bits) {
    const auto& part = function.values[id.value];
    if (part.kind == mir::ValueKind::ConstantInteger) {
        if (bits == 64) return !(upper ? part.integer_high : part.integer);
        return !static_cast<std::uint32_t>(part.integer >> (upper ? 32 : 0));
    }
    if (part.kind == mir::ValueKind::Cast && part.cast == mir::CastOperation::ZeroExtend)
        return upper && type_bits(hir, function.values[part.operands[0].value].type) <= bits;
    if (part.kind != mir::ValueKind::Binary ||
        part.binary != (upper ? mir::BinaryOperation::ShiftRightLogical : mir::BinaryOperation::ShiftLeft))
        return false;
    const auto& shift = function.values[part.operands[1].value];
    return shift.kind == mir::ValueKind::ConstantInteger && shift.integer == bits;
}

// On a 32-bit machine the two passes of expand_wide_integers leave
// four-word integers only at ABI boundaries. Split and join in order of
// significance. Only chunks() needs to know the target's byte order.
void FunctionSelector::lower_four_words(const mir::ManagedValue& item) {
    using mir::BinaryOperation;
    using mir::CastOperation;
    using mir::ValueKind;
    const auto words = [&](mir::ValueId id) { return four_words_.at(id.value); };
    switch (item.kind) {
    case ValueKind::ConstantFloating:
    case ValueKind::ConstantInteger: {
        const auto to = words(item.id);
        constant(to[0], item.integer);
        constant(to[1], item.integer >> 32);
        constant(to[2], item.integer_high);
        constant(to[3], item.integer_high >> 32);
        return;
    }
    case ValueKind::Undefined:
        for (const auto word : words(item.id)) emit(machine::implicit_def(word, item.location));
        return;
    case ValueKind::Cast: {
        const auto source = item.operands.front();
        if (item.cast == CastOperation::Reinterpret && four_words_.contains(source.value) &&
            four_words_.contains(item.id.value)) {
            const auto from = words(source);
            const auto to = words(item.id);
            for (unsigned i = 0; i < to.size(); ++i) copy(to[i], from[i]);
            return;
        }
        if (item.cast == CastOperation::Truncate && wide_.contains(item.id.value)) {
            const auto [low, high] = wide_.at(item.id.value);
            const auto from = words(source);
            copy(low, from[0]);
            copy(high, from[1]);
            return;
        }
        if (item.cast == CastOperation::ZeroExtend && wide_.contains(source.value)) {
            const auto [low, high] = wide_.at(source.value);
            const auto to = words(item.id);
            copy(to[0], low);
            copy(to[1], high);
            constant(to[2], 0);
            constant(to[3], 0);
            return;
        }
        break;
    }
    case ValueKind::Binary: {
        const auto left = words(item.operands[0]);
        const auto to = words(item.id);
        if (item.binary == BinaryOperation::BitOr) {
            const auto right = words(item.operands[1]);
            for (unsigned i = 0; i < to.size(); ++i) {
                if (empty_half(*source_, hir_, item.operands[0], i >= 2, 64)) copy(to[i], right[i]);
                else if (empty_half(*source_, hir_, item.operands[1], i >= 2, 64)) copy(to[i], left[i]);
                else bitwise(item.binary, to[i], left[i], right[i]);
            }
            return;
        }
        if (constant_of(item.operands[1]) != 64) break;
        if (item.binary == BinaryOperation::ShiftLeft) {
            constant(to[0], 0);
            constant(to[1], 0);
            copy(to[2], left[0]);
            copy(to[3], left[1]);
            return;
        }
        if (item.binary == BinaryOperation::ShiftRightLogical) {
            copy(to[0], left[2]);
            copy(to[1], left[3]);
            constant(to[2], 0);
            constant(to[3], 0);
            return;
        }
        break;
    }
    default: break;
    }
    diagnostics_.error(item.location, std::string(facts_.name) + " selection met an unexpanded 128-bit integer operation");
}

void FunctionSelector::lower_wide(const mir::ManagedValue& item) {
    using mir::ValueKind;
    if (lower_pair_arithmetic(item)) return;
    const auto bytes = 2 * word_bits_ / 8U;
    const auto halves = [&](mir::ValueId id) { return wide_.at(id.value); };
    switch (item.kind) {
    case ValueKind::Undefined: {
        const auto [low, high] = halves(item.id);
        emit(machine::implicit_def(low, item.location));
        emit(machine::implicit_def(high, item.location));
        return;
    }
    case ValueKind::ConstantFloating:
    case ValueKind::ConstantInteger: {
        const auto [low, high] = halves(item.id);
        constant(low, item.integer);
        constant(high, word_bits_ < 64 ? item.integer >> word_bits_ : item.integer_high);
        return;
    }
    case ValueKind::Cast: {
        const auto source = item.operands.front();
        const bool from_wide = wide_.contains(source.value);
        const bool to_wide = wide_.contains(item.id.value);
        if (item.cast == mir::CastOperation::Reinterpret && from_wide != to_wide) {
            const auto single = from_wide ? item.id : source;
            if (is_floating(hir_, value(single).type) && bits_of(single) == 2 * word_bits_) {
                const auto [low, high] = halves(from_wide ? source : item.id);
                if (from_wide) join_pair(reg(single), low, high);
                else split_pair(low, high, reg(single));
                return;
            }
        }
        if (from_wide && to_wide) {
            const auto [low, high] = halves(source);
            const auto [to_low, to_high] = halves(item.id);
            copy(to_low, low);
            copy(to_high, high);
            return;
        }
        if (from_wide) {
            if (item.cast != mir::CastOperation::Truncate &&
                item.cast != mir::CastOperation::Reinterpret) {
                break;
            }
            copy(reg(item.id), halves(source).first);
            return;
        }
        if (item.cast != mir::CastOperation::ZeroExtend &&
            item.cast != mir::CastOperation::SignExtend) {
            break;
        }
        const bool is_signed = item.cast == mir::CastOperation::SignExtend;
        const auto [low, high] = halves(item.id);
        const auto extended = extend(reg(source), bits_of(source), is_signed, word_bits_);
        copy(low, extended);
        if (is_signed) {
            shift(mir::BinaryOperation::ShiftRightArithmetic, high, low, word_bits_ - 1);
        } else {
            constant(high, 0);
        }
        return;
    }
    case ValueKind::Binary: {
        const auto [left_low, left_high] = halves(item.operands[0]);
        const auto [low, high] = halves(item.id);
        if (item.binary == mir::BinaryOperation::BitAnd ||
            item.binary == mir::BinaryOperation::BitOr ||
            item.binary == mir::BinaryOperation::BitXor) {
            const auto [right_low, right_high] = halves(item.operands[1]);
            const auto combine = [&](Register to, Register left, Register right, bool upper) {
                const bool lzero = empty_half(*source_, hir_, item.operands[0], upper, word_bits_);
                const bool rzero = empty_half(*source_, hir_, item.operands[1], upper, word_bits_);
                if (!lzero && !rzero) bitwise(item.binary, to, left, right);
                else if (item.binary == mir::BinaryOperation::BitAnd) constant(to, 0);
                else copy(to, lzero ? right : left);
            };
            combine(low, left_low, right_low, false);
            combine(high, left_high, right_high, true);
            return;
        }
        const auto count = constant_of(item.operands[1]);
        const bool left_shift = item.binary == mir::BinaryOperation::ShiftLeft;
        const bool arithmetic = item.binary == mir::BinaryOperation::ShiftRightArithmetic;
        if (!count || (!left_shift && !arithmetic &&
                       item.binary != mir::BinaryOperation::ShiftRightLogical)) {
            break;
        }
        const auto amount = static_cast<unsigned>(*count % (2 * word_bits_));
        // The half the bits move from and into, and the other half.
        const auto from = left_shift ? left_low : left_high;
        const auto other = left_shift ? left_high : left_low;
        const auto near = left_shift ? high : low;
        const auto far = left_shift ? low : high;
        if (amount == 0) {
            copy(low, left_low);
            copy(high, left_high);
        } else if (amount >= word_bits_) {
            if (amount == word_bits_) {
                copy(near, from);
            } else {
                shift(item.binary, near, from, amount - word_bits_);
            }
            if (arithmetic) {
                shift(item.binary, far, from, word_bits_ - 1);
            } else {
                constant(far, 0);
            }
        } else {
            const auto moved = left_shift ? shift_right(from, word_bits_ - amount, word_bits_)
                                          : shift_left(from, word_bits_ - amount, word_bits_);
            const auto kept = left_shift ? shift_left(other, amount, word_bits_)
                                         : shift_right(other, amount, word_bits_);
            bitwise(mir::BinaryOperation::BitOr, near, kept, moved);
            shift(item.binary, far, from, amount);
        }
        return;
    }
    case ValueKind::Phi:
        for (const bool high_half : {false, true}) {
            auto instruction = target(facts_.phi);
            for (const auto& incoming : item.incoming) {
                const auto pair = halves(incoming.value);
                const auto source = high_half ? pair.second : pair.first;
                instruction.operands.push_back(block_operand(incoming.predecessor.value));
                instruction.operands.push_back(register_operand(source));
                instruction.uses.push_back(source);
            }
            const auto pair = halves(item.id);
            instruction.defs.push_back(high_half ? pair.second : pair.first);
            emit(std::move(instruction));
        }
        return;
    case ValueKind::Select: {
        const auto truth = halves(item.operands[1]);
        const auto falsity = halves(item.operands[2]);
        const auto [low, high] = halves(item.id);
        choose(item.operands[0], {{low, truth.first, falsity.first}, {high, truth.second, falsity.second}});
        return;
    }
    case ValueKind::Load: load_wide(item, Address::in_slot({item.slot->value})); return;
    case ValueKind::PointerLoad: load_wide(item, address_of(item.operands[0], bytes)); return;
    case ValueKind::IndexedLoad:
        load_wide(item, indexed_address(item.operands[0], item.operands[1], bytes, bytes));
        return;
    case ValueKind::GlobalLoad: load_wide(item, object_address(*item.object, 0, bytes)); return;
    case ValueKind::Store: store_wide(item, item.operands[0], Address::in_slot({item.slot->value})); return;
    case ValueKind::PointerStore: store_wide(item, item.operands[1], address_of(item.operands[0], bytes)); return;
    case ValueKind::GlobalStore: store_wide(item, item.operands[0], object_address(*item.object, 0, bytes)); return;
    default: break;
    }
    diagnostics_.error(item.location, std::string(facts_.name) + " selection met an unexpanded " +
                                          std::to_string(2 * word_bits_) + "-bit integer operation");
}

// The halves lie in memory as the target orders bytes.
void FunctionSelector::load_wide(const mir::ManagedValue& item, const Address& address) {
    const auto bytes = word_bits_ / 8U;
    const auto alignment = access_alignment(item, item.type);
    const auto base = advanced(address, 0, bytes);
    auto [first, second] = wide_.at(item.id.value);
    if (big_endian_) std::swap(first, second);
    copy(first, load_piece(base, word_bits_, alignment, item.is_volatile_access));
    copy(second, load_piece(advanced(base, bytes, bytes), word_bits_, alignment, item.is_volatile_access));
}

void FunctionSelector::store_wide(const mir::ManagedValue& item, mir::ValueId data, const Address& address) {
    const auto bytes = word_bits_ / 8U;
    const auto alignment = access_alignment(item, value(data).type);
    const auto base = advanced(address, 0, bytes);
    auto [first, second] = wide_.at(data.value);
    if (big_endian_) std::swap(first, second);
    store_piece(first, base, word_bits_, alignment, item.is_volatile_access);
    store_piece(second, advanced(base, bytes, bytes), word_bits_, alignment, item.is_volatile_access);
}

// --- Records ---

std::uint32_t FunctionSelector::aggregate_bytes(hir::TypeId type) const {
    return static_cast<std::uint32_t>(hir::natural_size(hir_, type, target_).value_or(1));
}

unsigned FunctionSelector::aggregate_alignment(hir::TypeId type) const {
    return static_cast<unsigned>(hir::natural_alignment(hir_, type, target_).value_or(1));
}

unsigned FunctionSelector::chunk_bytes(std::uint64_t remaining, unsigned alignment, unsigned limit) {
    unsigned bytes = limit;
    while (bytes > 1 && (bytes > remaining || bytes > alignment)) bytes /= 2;
    return bytes;
}

unsigned FunctionSelector::offset_alignment(std::uint64_t offset) {
    return offset == 0 ? 16U : std::min<unsigned>(16, static_cast<unsigned>(offset & (~offset + 1U)));
}

// A whole local read immediately consumed by another whole local store
// or by the return needs no snapshot. The slots either have separate
// storage or coincide exactly. Keep snapshots for pointer stores, where
// a destination inside the source could overwrite bytes still to read.
void FunctionSelector::fold_record_homes() {
    using K = mir::ValueKind;
    for (const auto& block : source_->blocks) {
        for (std::size_t n = 0; n < block.values.size(); ++n) {
            const auto id = block.values[n];
            const auto& read = value(id);
            if (!aggregates_.contains(id.value) || uses_[id.value] != 1 ||
                !is_aggregate(hir_, read.type)) continue;
            if (read.kind == K::Call && !read.slot && !read.must_tail && n + 1 < block.values.size()) {
                const auto& store = value(block.values[n + 1]);
                if (!accesses_ || store.kind != K::Store || store.operands.front() != id ||
                    store.is_volatile_access || store.partial_update_read || store.copy_out_read ||
                    read.effect_output != store.effect_input || !read.callee) continue;
                const auto& callee = hir_.function(*read.callee);
                const auto& slot = source_->slots[store.slot->value];
                if (callee.naked || hir::manual_interface(callee) || callee.returns_twice() ||
                    slot.type != read.type || slot.result || slot.source_parameter || slot.live_on_return ||
                    slot.physical_location || slot.provides_storage || slot.rounded_alignment ||
                    slot.is_volatile || slot.variadic_binding || !source_->labels.empty()) continue;
                // A call exposed by late inlining can still deliver into
                // a local. Check all aliases, including shared frame homes.
                const auto access = accesses_->access(store);
                if (!access || accesses_->call_may_reach(read, *access)) continue;
                auto& home = aggregates_.at(id.value);
                result_.function.stack_slots[home.value].elided = true;
                home = {slot.id.value};
                vanishing_values_.insert(store.id.value);
                continue;
            }
            if (read.kind != K::Load || read.is_volatile_access) continue;
            const auto& slot = source_->slots[read.slot->value];
            if (slot.result || slot.physical_location || slot.is_volatile || slot.type != read.type ||
                aggregate_alignment(read.type) < 4) continue;
            auto next = n + 1;
            // Lifetime markers emit no instructions. A read at return
            // still precedes any reuse or destruction of the frame.
            while (next < block.values.size() && value(block.values[next]).kind == K::LifetimeEnd) ++next;
            if (next < block.values.size()) {
                const auto& store = value(block.values[next]);
                if (store.kind != K::Store || store.is_volatile_access || store.operands.front() != id) continue;
            } else {
                const auto& end = block.terminator;
                if (end.kind != mir::TerminatorKind::Return || end.in_memory || end.value != id ||
                    layout_->results.size() != 1 || !layout_->results.front().indirect) continue;
            }
            auto& home = aggregates_.at(id.value);
            result_.function.stack_slots[home.value].elided = true;
            home = {slot.id.value};
            vanishing_values_.insert(id.value);
        }
    }
    if (options_.stack_reuse != StackReuse::All || aggregates_.size() < 2) return;
    // The frame allocator knows the source locals, but these snapshots
    // only came into existence at selection. Reuse equal-sized homes
    // whose complete live intervals lie in one block. A PHI can take
    // an address in the entry block and use it on a backedge.
    const mir::UseLists uses(*source_);
    struct Interval { std::uint32_t color; std::size_t end; };
    std::map<std::pair<unsigned, unsigned>, std::vector<Interval>> homes;
    auto next_color = machine::next_frame_color(result_.function);
    std::vector<std::size_t> position(source_->values.size());
    std::size_t sequence = 0;
    for (const auto& block : source_->blocks) {
        for (auto id : block.values) position[id.value] = ++sequence;
        ++sequence;
        for (auto id : block.values) {
            const auto found = aggregates_.find(id.value);
            if (found == aggregates_.end() || found->second.value < source_->slots.size()) continue;
            const auto& item = value(id);
            if (item.kind == K::Phi || item.kind == K::Parameter || !is_aggregate(hir_, item.type)) continue;
            auto& slot = result_.function.stack_slots[found->second.value];
            if (slot.elided || slot.frame_color || slot.kind != machine::StackSlotKind::Local) continue;
            const auto begin = position[id.value];
            auto end = begin;
            for (const auto& use : uses.uses(id)) {
                if (use.block != block.id || use.kind == mir::UseKind::PhiIncoming) {
                    end = 0;
                    break;
                }
                end = std::max(end, use.user ? position[use.user->value] : sequence);
            }
            if (end <= begin) continue;
            auto& pool = homes[{slot.size, slot.alignment}];
            auto at = std::ranges::find_if(pool, [&](auto interval) { return interval.end < begin; });
            if (at == pool.end()) {
                slot.frame_color = next_color;
                pool.push_back({next_color++, end});
            } else {
                slot.frame_color = at->color;
                at->end = end;
            }
        }
    }
}

void FunctionSelector::copy_bytes(const Address& to, const Address& from, std::uint64_t size,
                                  unsigned alignment) {
    auto destination = to;
    auto source = from;
    // A register base and its index or symbol are folded first.
    if (destination.kind == Address::Kind::Indexed || destination.kind == Address::Kind::Symbol) {
        destination = advanced(destination, 0, 8);
    }
    if (source.kind == Address::Kind::Indexed || source.kind == Address::Kind::Symbol) {
        source = advanced(source, 0, 8);
    }
    const auto limit = copy_unit();
    const auto usable = assumed_alignment(alignment);
    std::uint64_t offset = 0;
    const auto words = word_copy_limit();
    const auto unit = chunk_bytes(size, usable, limit);
    const bool multiple = compact_copies_ && alignment >= 4 && size / 4 >= word_copy_minimum() &&
                          size / 4 <= words;
    // Keep straight-line copies beyond the register-list limit at speed.
    const bool compact_loop = compact_copies_ && options_.optimize_for != OptimizationGoal::Speed &&
                              !multiple && size / unit > 12U;
    if (size > large_record_copy_threshold || compact_loop) {
        const auto count = size / unit;
        auto loop = target(facts_.copy_loop);
        loop.uses = {address_register(destination), address_register(source)};
        loop.operands = {immediate_operand(unit), immediate_operand(count)};
        loop.may_be_unaligned = alignment < unit;
        loop.may_load = loop.may_store = loop.has_side_effects = true;
        emit(std::move(loop));
        large_copies_ = true;
        offset = count * unit;
    } else if (multiple) {
        // One allocated scratch guarantees progress even when nothing
        // else is free. The final list is chosen with physical liveness.
        auto transfer = target(word_copy_opcode());
        transfer.uses = {address_register(destination), address_register(source)};
        transfer.defs = {new_register(32)};
        transfer.operands = {immediate_operand(size / 4)};
        transfer.may_load = transfer.may_store = transfer.has_side_effects = true;
        emit(std::move(transfer));
        offset = size & ~std::uint64_t{3};
    }
    // An incoming stack argument has its own storage. Load two wide
    // units before storing either so targets can combine each pair.
    if (source.kind == Address::Kind::Slot && limit * 8U > word_bits_ && usable >= limit &&
        result_.function.stack_slots[source.slot.value].kind == machine::StackSlotKind::IncomingArgument) {
        for (; size - offset >= 2U * limit; offset += 2U * limit) {
            const auto low = static_cast<std::int64_t>(offset);
            const auto a = new_floating(limit * 8U);
            const auto b = new_floating(limit * 8U);
            load_bytes(a, advanced(source, low, limit), limit, false, false);
            load_bytes(b, advanced(source, low + limit, limit), limit, false, false);
            store(a, advanced(destination, low, limit), limit);
            store(b, advanced(destination, low + limit, limit), limit);
        }
    }
    for (; offset < size;) {
        const auto bytes = chunk_bytes(size - offset, usable, limit);
        const auto data = bytes * 8U > word_bits_ ? new_floating(bytes * 8U) : new_register(operation_bits(bytes * 8U));
        load_bytes(data, advanced(source, static_cast<std::int64_t>(offset), bytes), bytes,
                   false, false, alignment);
        store(data, advanced(destination, static_cast<std::int64_t>(offset), bytes), bytes, alignment);
        offset += bytes;
    }
}

void FunctionSelector::expand_record_copy_loops() {
    using Id = machine::BlockId;
    auto& function = result_.function;
    unsigned next_block = 0;
    for (const auto& block : function.blocks) next_block = std::max(next_block, block.id.value + 1U);
    for (std::size_t index = 0; index < function.blocks.size(); ++index) {
        auto& before = function.blocks[index];
        const auto copy = std::ranges::find_if(before.instructions,
            [&](const auto& instruction) { return instruction.opcode == facts_.copy_loop; });
        if (copy == before.instructions.end()) continue;
        const auto item = *copy;
        const auto before_id = before.id;
        const Id loop_id{next_block++};
        const Id done_id{next_block++};
        machine::Block loop, done;
        loop.id = loop_id;
        done.id = done_id;
        for (auto* block : {&loop, &done}) {
            block->location = item.location;
            block->reachable = before.reachable;
            block->origins = before.origins;
        }
        done.successors = std::move(before.successors);
        done.instructions.assign(std::make_move_iterator(copy + 1),
                                 std::make_move_iterator(before.instructions.end()));
        before.instructions.erase(copy, before.instructions.end());
        // A block with many copies would keep room for its rest each time.
        before.instructions.shrink_to_fit();

        // The continuation inherits all old outgoing edges, including
        // any backedge into the block that contains the copy.
        for (const auto successor : done.successors) {
            auto& target = *std::ranges::find(function.blocks, successor, &machine::Block::id);
            std::ranges::replace(target.predecessors, before_id, done_id);
            for (auto& instruction : target.instructions) {
                if (instruction.opcode != facts_.phi) continue;
                for (auto& operand : instruction.operands) {
                    if (auto* edge = std::get_if<machine::BlockOperand>(&operand);
                        edge && edge->target == before_id) edge->target = done_id;
                }
            }
        }
        done.predecessors = {loop_id};
        loop.predecessors = {before_id, loop_id};
        loop.successors = {loop_id, done_id};
        before.successors = {loop_id};
        location_ = item.location;
        site_ = item.inline_site;
        fill_copy_loop(item, before, loop, done_id);
        const auto position = std::ranges::find(function.layout, before_id);
        function.layout.insert(position + 1, {loop_id, done_id});
        function.blocks.push_back(std::move(loop));
        function.blocks.push_back(std::move(done));
    }
    block_ = nullptr;
}

void FunctionSelector::indexed_copy_loop(const Instruction& item, machine::Block& before, machine::Block& loop,
                           machine::BlockId done, machine::TargetOpcodeId add, machine::TargetOpcodeId compare,
                           Register flags, unsigned ne) {
    const auto bytes = static_cast<unsigned>(std::get<machine::ImmediateOperand>(item.operands[0]).value);
    const auto count = std::get<machine::ImmediateOperand>(item.operands[1]).value;
    const auto current = new_register(word_bits_);
    const auto next = new_register(word_bits_);
    block_ = &before;
    const auto first = constant(word_bits_, 0);
    const auto end = constant(word_bits_, count * bytes);
    Instruction jump;
    jump.kind = machine::InstructionKind::Branch;
    jump.operands = {block_operand(loop.id.value)};
    emit(std::move(jump));
    block_ = &loop;
    auto phi = target(facts_.phi);
    phi.defs = {current};
    phi.uses = {first, next};
    phi.operands = {block_operand(before.id.value), register_operand(first),
                    block_operand(loop.id.value), register_operand(next)};
    emit(std::move(phi));
    const auto data = new_register(word_bits_);
    const auto alignment = item.may_be_unaligned ? 1U : bytes;
    load_bytes(data, Address::indexed(item.uses[1], current, 0), bytes, false, false, alignment);
    store(data, Address::indexed(item.uses[0], current, 0), bytes, alignment);
    define(add, next, {current}, {bytes});

    Instruction branch;
    branch.kind = machine::InstructionKind::ConditionalBranch;
    branch.operands = {immediate_operand(ne)};
    if (compare.valid()) {
        define(compare, flags, {next, end});
        branch.uses = {flags};
    } else {
        branch.uses = {next, end};
        branch.operands.push_back(register_operand(next));
        branch.operands.push_back(register_operand(end));
    }
    branch.operands.push_back(block_operand(loop.id.value));
    branch.operands.push_back(block_operand(done.value));
    emit(std::move(branch));
}

Register FunctionSelector::load_piece(const Address& address, unsigned bits, unsigned alignment,
                                      bool is_volatile, unsigned carrier) {
    const auto total = (bits + 7U) / 8U;
    const auto usable = assumed_alignment(alignment);
    if (carrier == 0) carrier = total * 8U;
    std::optional<Register> value;
    for (unsigned offset = 0; offset < total;) {
        const auto bytes = chunk_bytes(total - offset, usable);
        const auto distance = big_endian_ ? carrier - (offset + bytes) * 8U : offset * 8U;
        auto part = new_register(word_bits_);
        load_bytes(part, advanced(address, offset, bytes), bytes, false, is_volatile, alignment);
        if (distance != 0) part = shift_left(part, distance, word_bits_);
        value = value ? either(*value, part, word_bits_) : part;
        offset += bytes;
    }
    return *value;
}

void FunctionSelector::store_piece(Register data, const Address& address, unsigned bits, unsigned alignment,
                                   bool is_volatile, unsigned carrier) {
    const auto total = (bits + 7U) / 8U;
    const auto usable = assumed_alignment(alignment);
    if (carrier == 0) carrier = total * 8U;
    for (unsigned offset = 0; offset < total;) {
        const auto bytes = chunk_bytes(total - offset, usable);
        const auto distance = big_endian_ ? carrier - (offset + bytes) * 8U : offset * 8U;
        const auto part = distance == 0 ? data : shift_right(data, distance, word_bits_);
        store(part, advanced(address, offset, bytes), bytes, alignment, is_volatile);
        offset += bytes;
    }
}

std::vector<Register> FunctionSelector::chunks(mir::ValueId id) {
    if (const auto found = vector_parts_.find(id.value); found != vector_parts_.end()) return found->second;
    if (const auto found = four_words_.find(id.value); found != four_words_.end()) {
        const auto& words = found->second;
        if (big_endian_) return {words.rbegin(), words.rend()};
        return {words.begin(), words.end()};
    }
    if (const auto found = wide_.find(id.value); found != wide_.end()) {
        const auto [low, high] = found->second;
        return big_endian_ ? std::vector{high, low} : std::vector{low, high};
    }
    return {reg(id)};
}

unsigned FunctionSelector::piece_distance(const ValuePiece& piece, unsigned bits) const {
    const auto inner = piece.value_bit_offset % word_bits_;
    if (!big_endian_) return inner;
    return inner + piece.value_bits < bits ? bits - inner - piece.value_bits : 0U;
}

std::optional<Register> FunctionSelector::piece_of(const std::vector<Register>& parts, const ValuePiece& piece) {
    // A vector travels whole, or as lanes of its pieces' width.
    if (parts.size() == 1 && floating_register(parts.front()) && parts.front().mode.bits == facts_.vector_bits &&
        facts_.vector_bits > word_bits_) {
        if (piece.value_bit_offset == 0 && piece.value_bits == facts_.vector_bits) return parts.front();
        return vector_piece(parts.front(), piece);
    }
    const auto chunk = piece.value_bit_offset / word_bits_;
    const auto inner = piece.value_bit_offset % word_bits_;
    if (chunk >= parts.size() || inner + piece.value_bits > word_bits_) return std::nullopt;
    const auto source = parts[chunk];
    const auto distance = piece_distance(piece, source.mode.bits);
    if (distance == 0) return source;
    return shift_right(source, distance, operation_bits(source.mode.bits));
}

void FunctionSelector::compose(const std::vector<Register>& targets,
                               const std::vector<std::pair<Register, const ValuePiece*>>& parts) {
    // An f64 that the ABI passes in two word registers.
    if (word_bits_ == 32 && targets.size() == 1 && floating_register(targets.front()) && targets.front().mode.bits == 64 &&
        std::ranges::none_of(parts, [this](const auto& part) { return floating_register(part.first); })) {
        const auto low = new_register(32), high = new_register(32);
        compose(big_endian_ ? std::vector{high, low} : std::vector{low, high}, parts);
        join_pair(targets.front(), low, high);
        return;
    }
    // A vector from pieces: each the lane of its width at its offset.
    if (targets.size() == 1 && floating_register(targets.front()) &&
        targets.front().mode.bits == facts_.vector_bits && facts_.vector_bits > word_bits_) {
        compose_vector(targets.front(), parts);
        return;
    }
    for (std::size_t chunk = 0; chunk < targets.size(); ++chunk) {
        const auto to = targets[chunk];
        const auto width = operation_bits(to.mode.bits);
        std::optional<Register> value;
        for (const auto& [source, piece] : parts) {
            if (piece->value_bit_offset / word_bits_ != chunk) continue;
            const auto distance = piece_distance(*piece, to.mode.bits);
            auto part = source;
            // A narrower piece's carrier bits above it are unspecified.
            if (piece->value_bits < to.mode.bits && parts.size() > 1) {
                part = low_bits(part, piece->value_bits, width);
            }
            if (distance != 0) part = shift_left(part, distance, width);
            value = value ? either(*value, part, width) : part;
        }
        if (value) {
            move(to, *value);
        } else if (floating_register(to)) {
            floating_constant(to, 0);
        } else {
            constant(to, 0);
        }
    }
}

void FunctionSelector::lower_aggregate(const mir::ManagedValue& item) {
    using mir::ValueKind;
    const auto type = item.kind == ValueKind::Store || item.kind == ValueKind::PointerStore ||
                              item.kind == ValueKind::GlobalStore
                          ? value(item.operands.back()).type
                          : item.type;
    const auto size = aggregate_bytes(type);
    const auto alignment = std::min(16U, access_alignment(item, type));
    const auto own = [&](mir::ValueId id) { return Address::in_slot(aggregates_.at(id.value)); };
    switch (item.kind) {
    case ValueKind::Load:
        copy_bytes(own(item.id), Address::in_slot({item.slot->value}), size, alignment);
        return;
    case ValueKind::Store:
        copy_bytes(Address::in_slot({item.slot->value}), own(item.operands.front()), size,
                   alignment);
        return;
    case ValueKind::PointerLoad:
        copy_bytes(own(item.id), address_of(item.operands.front(), 8), size,
                   item.memory_alignment != 0 ? std::min(alignment, item.memory_alignment)
                                              : alignment);
        return;
    case ValueKind::PointerStore:
        copy_bytes(address_of(item.operands[0], 8), own(item.operands[1]), size,
                   item.memory_alignment != 0 ? std::min(alignment, item.memory_alignment)
                                              : alignment);
        return;
    case ValueKind::IndexedLoad:
        copy_bytes(own(item.id),
                   indexed_address(item.operands[0], item.operands[1],
                                   storage_size(hir_, item.type, target_), 8),
                   size, alignment);
        return;
    case ValueKind::GlobalLoad:
    case ValueKind::GlobalStore: {
        const auto address = object_address(*item.object, 0, 1);
        if (item.kind == ValueKind::GlobalLoad) {
            copy_bytes(own(item.id), address, size, alignment);
        } else {
            copy_bytes(address, own(item.operands.front()), size, alignment);
        }
        return;
    }
    case ValueKind::Cast:
        if (item.cast == mir::CastOperation::Reinterpret &&
            aggregates_.contains(item.operands.front().value)) {
            copy_bytes(own(item.id), own(item.operands.front()), size, 16);
            return;
        }
        break;
    case ValueKind::Select: {
        // A copy from the selected value's slot.
        const auto truth = slot_address(aggregates_.at(item.operands[1].value), 0);
        const auto falsity = slot_address(aggregates_.at(item.operands[2].value), 0);
        const auto chosen = new_register(word_bits_);
        choose(item.operands[0], {{chosen, truth, falsity}});
        copy_bytes(own(item.id), Address::at(chosen), size, 16);
        return;
    }
    case ValueKind::Phi: {
        // A PHI of the incoming values' slot addresses, which the entry
        // computes, and a copy from the chosen slot after the block's
        // PHIs, through a temporary so that PHIs may exchange values.
        auto instruction = target(facts_.phi);
        for (const auto& incoming : item.incoming) {
            const auto source = entry_address(aggregates_.at(incoming.value.value));
            instruction.operands.push_back(block_operand(incoming.predecessor.value));
            instruction.operands.push_back(register_operand(source));
            instruction.uses.push_back(source);
        }
        const auto chosen = new_register(word_bits_);
        instruction.defs.push_back(chosen);
        emit(std::move(instruction));
        pending_phi_copies_.push_back(
            {chosen, temporary_slot(size, facts_.stack_alignment, "$aggregate.phi", item.location),
             aggregates_.at(item.id.value), size});
        return;
    }
    default: break;
    }
    unsupported(item.location, "record and array values that convert to other types");
}

Register FunctionSelector::entry_address(machine::StackSlotId slot) {
    if (const auto found = entry_addresses_.find(slot.value); found != entry_addresses_.end()) {
        return found->second;
    }
    const auto address = new_register(word_bits_);
    auto instruction = target(facts_.stack_address);
    instruction.operands.push_back(machine::StackSlotOperand{slot, 0, machine::IntegerMode{word_bits_}});
    instruction.defs.push_back(address);
    // This address is formed in the prologue, before the choice of
    // record that needs it. It does not execute that source statement.
    instruction.location = source_->location;
    entry_code_.push_back(std::move(instruction));
    entry_addresses_.emplace(slot.value, address);
    return address;
}

Register FunctionSelector::slot_address(machine::StackSlotId slot, std::int32_t offset) {
    const auto address = new_register(word_bits_);
    auto instruction = target(facts_.stack_address);
    instruction.operands.push_back(machine::StackSlotOperand{slot, offset, machine::IntegerMode{word_bits_}});
    instruction.defs.push_back(address);
    // The argument area follows the stack pointer, all other slots keep their place.
    if (moves_stack_ && result_.outgoing_arguments == slot)
        instruction.uses.push_back(hard_register(facts_.stack_pointer, word_bits_));
    emit(std::move(instruction));
    return address;
}

void FunctionSelector::flush_phi_copies() {
    if (fold_homes_ && pending_phi_copies_.size() == 1) {
        // No parallel exchange to protect, even on a self edge.
        const auto& copy = pending_phi_copies_.front();
        result_.function.stack_slots[copy.temporary.value].elided = true;
        copy_bytes(Address::in_slot(copy.destination), Address::at(copy.source), copy.size, 16);
        pending_phi_copies_.clear();
        return;
    }
    for (const auto& copy : pending_phi_copies_) {
        copy_bytes(Address::in_slot(copy.temporary), Address::at(copy.source), copy.size, 16);
    }
    for (const auto& copy : pending_phi_copies_) {
        copy_bytes(Address::in_slot(copy.destination), Address::in_slot(copy.temporary),
                   copy.size, 16);
    }
    pending_phi_copies_.clear();
}

// A single address carries the complete value. Its register chunks are
// already in memory order, independently of the ABI's register order.
static bool whole_indirect(const auto& assignment, unsigned bits) {
    return assignment.indirect && assignment.pieces.size() == 1 &&
           assignment.pieces.front().indirect_value_bits == bits;
}

void FunctionSelector::memory_value(mir::ValueId id, const Address& address, bool read) {
    const auto type = value(id).type;
    const auto alignment = aggregate_alignment(type);
    if (const auto found = aggregates_.find(id.value); found != aggregates_.end()) {
        const auto home = Address::in_slot(found->second);
        copy_bytes(read ? home : address, read ? address : home, aggregate_bytes(type), alignment);
    } else if (vector_parts_.contains(id.value)) {
        vector_memory(id, address, read, alignment);
    } else {
        unsigned offset = 0;
        for (const auto part : chunks(id)) {
            const auto bytes = std::min<unsigned>((bits_of(id) + 7U) / 8U - offset,
                                                  (part.mode.bits + 7U) / 8U);
            const auto at = advanced(address, offset, bytes);
            if (read) load_bytes(part, at, bytes, is_signed_integer(hir_, type), false);
            else store(part, at, bytes);
            offset += bytes;
        }
    }
}

bool FunctionSelector::vector_word_pieces(mir::ValueId id, const auto& assignment) const {
    if (!vector_core_words() || assignment.indirect || big_endian_) return false;
    const auto it = vector_parts_.find(id.value);
    if (it == vector_parts_.end() || it->second.size() != 1) return false;
    if constexpr (requires { assignment.shadows; })
        if (!assignment.shadows.empty()) return false;
    const auto bits = it->second.front().mode.bits;
    if (assignment.pieces.size() * word_bits_ != bits || bits != bits_of(id)) return false;
    unsigned offset = 0;
    for (const auto& p : assignment.pieces) {
        if (p.value_bits != word_bits_ || p.value_bit_offset != offset ||
            p.location.kind != LocationKind::Register) return false;
        const auto unit = facts_.unit(p.location.reg);
        if (!unit || facts_.floating(*unit) || !facts_.transports(*unit)) return false;
        offset += word_bits_;
    }
    return true;
}

// Prove the layout again at the last consumer of MIR. The hint is
// neither an alias promise nor a reference to any other SSA value.
// In particular CSE can have shared a row or a partial transpose.
std::optional<FunctionSelector::Interleave> FunctionSelector::match_interleave(
        std::span<const mir::ValueId> block, unsigned lanes, unsigned bytes) const {
    using Id = mir::ValueId;
    const auto& first = value(block.front());
    const auto n = unsigned(first.rare->interleave);
    const bool store = first.kind == mir::ValueKind::PointerStore;
    const auto base = accesses_->decompose(first.operands[0]);
    std::vector<Id> rows;
    unsigned position = 0;
    while (rows.size() < n) {
        if (position == block.size()) return {};
        const auto& item = value(block[position++]);
        if (item.kind != first.kind) {
            if (item.effect_input || item.effect_output ||
                mir::traps_where_speculated(item, *source_, hir_, options_.floating_environment)) return {};
            continue;
        }
        if (item.is_volatile_access || item.partial_update_read || item.bit_field_region || item.lane_access ||
            item.access_offset.value_or(0) || item.rare->patch_sink || absorbed(item.id)) return {};
        const auto id = store ? item.operands[1] : item.id;
        if (value(id).type != value(store ? first.operands[1] : first.id).type) return {};
        const auto addr = accesses_->decompose(item.operands[0]);
        if (addr.base != base.base || addr.id != base.id || addr.index != base.index || addr.scale != base.scale ||
            std::uint64_t(addr.offset) - std::uint64_t(base.offset) != rows.size() * bytes) return {};
        rows.push_back(item.id);
    }
    // For a load, find the first permutation producing each column.
    // For a store, start at the rows and recover the source columns.
    // A three-way transpose may use a deeper network of VEXT/VZIP.
    const unsigned levels = n == 3 ? 12 : 2;
    std::vector<Id> columns(n);
    std::vector<Id> inner;
    const auto trace = [&](Id id, unsigned lane, unsigned depth) {
        for (unsigned level = 0; level < depth && mir::is_permutation(value(id)); ++level) {
            const auto& op = value(id);
            if (value(id).type != value(store ? first.operands[1] : first.id).type)
                return std::pair{Id{}, 0U};
            const auto index = mir::permutation_mask(op)[lane];
            id = op.operands[index / lanes];
            lane = index % lanes;
        }
        return std::pair{id, lane};
    };
    if (store) {
        // A triple can take a column directly in one row and
        // through an intermediate permutation in another. Stop
        // at the common column even if it too is a permutation.
        for (unsigned k = 0; k < n; ++k) {
            bool match = false;
            for (unsigned depth = 1; depth <= levels; ++depth) {
                const auto [id, lane] = trace(value(rows[k / lanes]).operands[1], k % lanes, depth);
                if (lane || id == Id{} || absorbed(id)) continue;
                match = true;
                for (unsigned i = k + n; i < n * lanes && match; i += n) {
                    const auto op = value(rows[i / lanes]).operands[1];
                    const auto want = std::pair{id, i / n};
                    match = false;
                    for (unsigned d = 1; d <= levels && !match; ++d)
                        match = trace(op, i % lanes, d) == want;
                }
                if (match) {
                    columns[k] = id;
                    break;
                }
            }
            if (!match) return {};
        }
    } else {
        unsigned found = 0;
        for (; found < n && position < block.size(); ++position) {
            const auto id = block[position];
            if (!mir::is_permutation(value(id)) || value(id).type != first.type || absorbed(id)) break;
            const auto [root, lane] = trace(id, 0, levels);
            const auto reg = std::ranges::find(rows, root);
            if (reg == rows.end()) return {};
            const auto k = static_cast<unsigned>(reg - rows.begin()) * lanes + lane;
            if (k >= n || columns[k] != Id{}) continue;
            bool match = true;
            for (unsigned i = 1; i < lanes; ++i) {
                const auto index = i * n + k;
                match &= trace(id, i, levels) == std::pair{rows[index / lanes], index % lanes};
            }
            if (match) {
                columns[k] = id;
                ++found;
            }
        }
        // Unused columns may disappear before selection. The
        // original loads must still cover the entire tuple and
        // every use must be accounted for below.
        if (found < 2) return {};
    }
    // Account for every use of each eliminated load or permutation.
    const auto& leaves = store ? columns : rows;
    for (auto id : store ? rows : columns) {
        if (id == Id{}) continue;
        const auto op = store ? value(id).operands[1] : id;
        if (!mir::is_permutation(value(op))) return {};
        if (std::ranges::find(inner, op) == inner.end()) inner.push_back(op);
    }
    for (unsigned j = 0; j < inner.size(); ++j) {
        const auto id = inner[j];
        if (inner.size() > 64 || !mir::is_permutation(value(id)) || absorbed(id)) return {};
        for (auto input : value(id).operands)
            if (std::ranges::find(leaves, input) == leaves.end() && std::ranges::find(inner, input) == inner.end())
                inner.push_back(input);
    }
    const auto local = [&](Id id) {
        unsigned uses = 0;
        for (auto op : inner)
            for (auto input : value(op).operands) uses += input == id;
        if (store)
            for (auto row : rows) uses += value(row).operands[1] == id;
        return uses == uses_[id.value];
    };
    if (!store) for (auto row : rows) if (!local(row)) return {};
    for (auto id : inner)
        if ((store || std::ranges::find(columns, id) == columns.end()) && !local(id)) return {};
    return Interleave{std::move(rows), std::move(columns), std::move(inner)};
}

unsigned FunctionSelector::next_tuple(std::span<const unsigned> order, unsigned& cursor,
                                      unsigned count, unsigned stride) {
    const auto size = static_cast<unsigned>(order.size());
    for (unsigned j = 0; j < size; ++j) {
        const auto k = (cursor + j) % size;
        if (k + count > size) continue;
        unsigned i = 1;
        while (i < count && order[k + i] == order[k] + i * stride) ++i;
        if (i != count) continue;
        cursor = k + count;
        return order[k];
    }
    return 0;
}

bool FunctionSelector::vector_register_pieces(mir::ValueId id, const auto& assignment) const {
    if (assignment.indirect || !vector_parts_.contains(id.value)) return false;
    if constexpr (requires { assignment.shadows; })
        if (!assignment.shadows.empty()) return false;
    const auto bits = bits_of(id);
    // A whole register wider than the usual transfer unit (ARM Q).
    // A pair of narrower locations still needs the ABI staging slot.
    const auto& parts = vector_parts_.at(id.value);
    if (parts.size() == 1 && bits > facts_.vector_bits && parts.front().mode.bits == bits) {
        if (assignment.pieces.size() != 1) return false;
        const auto& piece = assignment.pieces.front();
        const auto unit = facts_.unit(piece.location.reg);
        return piece.location.kind == LocationKind::Register && unit && facts_.floating(*unit) &&
               piece.value_bit_offset == 0 && piece.value_bits == bits;
    }
    return !assignment.pieces.empty() && std::ranges::all_of(assignment.pieces, [&](const ValuePiece& piece) {
        const auto offset = piece.value_bit_offset;
        const auto unit = facts_.unit(piece.location.reg);
        return piece.location.kind == LocationKind::Register && unit && (facts_.floating(*unit) ||
               (vector_parts_.at(id.value).front().mode.bits < facts_.vector_bits && facts_.transports(*unit))) &&
               offset < bits && offset % facts_.vector_bits == 0 && piece.value_bits == std::min(facts_.vector_bits, bits - offset);
    });
}

unsigned FunctionSelector::vector_alignment(const mir::ManagedValue& item) const {
    if (item.slot || item.object) {
        return access_alignment(item, item.kind == mir::ValueKind::Store ||
                                      item.kind == mir::ValueKind::GlobalStore
                                          ? value(item.operands.front()).type
                                          : item.type);
    }
    if (item.memory_alignment != 0) return item.memory_alignment;
    const auto& pointer = hir_.type(value(item.operands.front()).type);
    return pointer.pointee ? static_cast<unsigned>(hir::natural_alignment(hir_, *pointer.pointee, target_).value_or(1))
                           : 1U;
}

bool FunctionSelector::lower_vector_transfer(const mir::ManagedValue& item) {
    using K = mir::ValueKind;
    const auto bytes = facts_.vector_bits / 8;
    const auto transfer = [&](mir::ValueId id, const Address& address, bool read) {
        vector_memory(id, address, read, vector_alignment(item), item.is_volatile_access);
        return true;
    };
    switch (item.kind) {
    case K::Load: return transfer(item.id, Address::in_slot({item.slot->value}), true);
    case K::Store: return transfer(item.operands.front(), Address::in_slot({item.slot->value}), false);
    case K::PointerLoad: return transfer(item.id, address_of(item.operands[0], bytes), true);
    case K::PointerStore: return transfer(item.operands[1], address_of(item.operands[0], bytes), false);
    case K::GlobalLoad: return transfer(item.id, object_address(*item.object, 0, bytes), true);
    case K::GlobalStore: return transfer(item.operands.front(), object_address(*item.object, 0, bytes), false);
    case K::IndexedLoad:
        return transfer(item.id, indexed_address(item.operands[0], item.operands[1],
                                                 element_size(value(item.operands[0])), bytes), true);
    case K::Phi: {
        const auto& parts = vector_parts_.at(item.id.value);
        for (unsigned part = 0; part < parts.size(); ++part) {
            auto phi = target(facts_.phi);
            for (const auto& incoming : item.incoming) {
                const auto source = vector_parts_.at(incoming.value.value)[part];
                phi.operands.push_back(block_operand(incoming.predecessor.value));
                phi.operands.push_back(register_operand(source));
                phi.uses.push_back(source);
            }
            phi.defs.push_back(parts[part]);
            emit(std::move(phi));
        }
        return true;
    }
    default: return false;
    }
}

machine::StackSlotId FunctionSelector::vector_slot(mir::ValueId id, bool spill) {
    const auto slot = temporary_slot(bits_of(id) / 8, vector_slot_alignment(), "$vector", location_);
    if (spill) vector_memory(id, Address::in_slot(slot), false, vector_slot_alignment());
    return slot;
}

// --- Slots and function setup ---

machine::StackSlotId FunctionSelector::temporary_slot(std::uint32_t size, std::uint32_t alignment,
                                                      std::string name, SourceLocation location) {
    auto& function = result_.function;
    machine::StackSlot slot;
    slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
    slot.kind = machine::StackSlotKind::Local;
    slot.size = std::max<std::uint32_t>(size, 1);
    slot.alignment = alignment;
    slot.location = location;
    slot.name = std::move(name);
    function.stack_slots.push_back(std::move(slot));
    return function.stack_slots.back().id;
}

void FunctionSelector::create_slots() {
    constexpr std::uint64_t max_offset = std::numeric_limits<std::int32_t>::max();
    auto& function = result_.function;
    for (const auto& slot : source_->slots) {
        machine::StackSlot target;
        target.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
        target.kind = machine::StackSlotKind::Local;
        target.elided = slot.result;
        const auto size = hir::layout_size(hir_, slot.type, target_).value_or(0);
        target.alignment = std::max(
            {static_cast<unsigned>(hir::layout_alignment(hir_, slot.type, target_).value_or(1)),
             static_cast<unsigned>(hir::natural_alignment(hir_, slot.type, target_).value_or(1)),
             slot.minimum_alignment, 1U});
        // An object aligned beyond the stack sits at the slot's address
        // rounded up, within the room the rounding needs.
        std::uint32_t padding = 0;
        if (slot.rounded_alignment) {
            target.alignment = function.frame.stack_alignment;
            padding = slot.rounded_alignment - target.alignment;
        }
        if (size > max_offset || padding > max_offset - size) {
            unsupported(slot.location, "stack objects outside the signed 32-bit offset range");
            target.size = 1;
        } else {
            target.size = static_cast<std::uint32_t>(size + padding);
        }
        target.location = slot.location;
        target.name = slot.name;
        if (target.size == 0) {
            unsupported(slot.location, "stack objects without a fixed size");
            target.size = 1;
        }
        if (const auto location = manual_register(slot.physical_location)) {
            const auto unit = facts_.unit(*location);
            const auto* view = find_register(target_, *location);
            if (!unit || (!hir_.function(source_->source).naked && !(view && view->managed_read_only()))) {
                unsupported(slot.location, "register-bound local objects outside a naked function");
            } else {
                hard_slots_.emplace(slot.id.value, hard_register(*unit, type_bits(hir_, slot.type)));
                target.elided = true;
            }
        }
        function.stack_slots.push_back(std::move(target));
    }
}

void FunctionSelector::create_registers() {
    registers_.assign(source_->values.size(), std::nullopt);
    const auto quad = four_word_float(hir_, subtarget_);
    for (const auto& item : source_->values) {
        if (!has_result(item)) continue;
        const auto& type = hir_.type(item.type);
        // A split vector only reaches selection whole for ABI transport.
        const bool memory_vector = type.kind == hir::Type::Kind::Vector && !type.scalable &&
            target_.select_vector && !target_.select_vector(subtarget_, type_bits(hir_, *type.element),
                                                            type.lanes, is_floating(hir_, *type.element));
        if (item.kind == mir::ValueKind::SlotAddress && source_->slots[item.slot->value].result) {
            registers_[item.id.value] = result_addresses_.front().first;
        } else if (item.kind == mir::ValueKind::Call && item.slot) {
            aggregates_.emplace(item.id.value, machine::StackSlotId{item.slot->value});
        } else if (memory_vector || is_aggregate(hir_, item.type)) {
            aggregates_.emplace(item.id.value,
                                temporary_slot(aggregate_bytes(item.type), std::max(facts_.stack_alignment, aggregate_alignment(item.type)),
                                               "$aggregate." + std::to_string(item.id.value), item.location));
        } else if (word_bits_ == 32 && (wide_integer(item.type) ||
                   (quad && type.kind == hir::Type::Kind::Builtin && type.builtin == BuiltinType::F128))) {
            for (auto& word : four_words_[item.id.value]) word = new_register(word_bits_);
        } else if (const auto why = unsupported_type(item.type); !why.empty()) {
            unsupported(item.location, why);
        } else if (create_special_registers(item)) {
            continue;
        } else if (lives_in_pair(item.type)) {
            const auto low = new_register(word_bits_);
            wide_.emplace(item.id.value, std::pair{low, new_register(word_bits_)});
        } else {
            registers_[item.id.value] = lives_in_floating(item.type) ? new_floating(type_bits(hir_, item.type))
                                                                     : new_register(type_bits(hir_, item.type));
        }
    }
}

void FunctionSelector::capture_result_addresses() {
    if (layout_->results.empty() || !layout_->results.front().indirect) return;
    const auto& result = layout_->results.front();
    for (const auto& piece : result.pieces) {
        const auto physical = piece.location.kind == LocationKind::Register
                                  ? facts_.unit(piece.location.reg)
                                  : std::nullopt;
        if (!physical || facts_.floating(*physical) || !facts_.transports(*physical)) {
            unsupported(source_->location, "result addresses that the ABI passes on the stack");
            return;
        }
        const auto address = new_register(word_bits_);
        Instruction capture;
        capture.kind = machine::InstructionKind::Copy;
        capture.location = source_->location;
        capture.defs = {address};
        capture.uses = {hard_register(*physical, word_bits_)};
        captures_.push_back(std::move(capture));
        incoming_units_.emplace(address.id, *physical);
        result_addresses_.emplace_back(address, &piece);
    }
    if (!result.indirect_result_reg.empty()) {
        if (const auto physical = facts_.unit(result.indirect_result_reg)) {
            result_.result_registers.push_back(*physical);
        }
    }
}

machine::StackSlotId FunctionSelector::outgoing_slot(std::uint32_t size, unsigned alignment) {
    auto& function = result_.function;
    if (!result_.outgoing_arguments) {
        machine::StackSlot slot;
        slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
        slot.kind = machine::StackSlotKind::OutgoingArgument;
        slot.size = size;
        slot.alignment = facts_.stack_alignment;
        slot.location = function.location;
        slot.name = "$outgoing";
        result_.outgoing_arguments = slot.id;
        function.stack_slots.push_back(std::move(slot));
    }
    auto& slot = function.stack_slots[result_.outgoing_arguments->value];
    slot.size = std::max(slot.size, size);
    slot.alignment = std::max(slot.alignment, alignment);
    function.frame.outgoing_argument_alignment = slot.alignment;
    function.frame.outgoing_argument_size = slot.size;
    return *result_.outgoing_arguments;
}

machine::StackSlotId FunctionSelector::incoming_slot(std::uint32_t offset, std::uint32_t size,
                                                     SourceLocation location) {
    auto& function = result_.function;
    machine::StackSlot slot;
    slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
    slot.kind = machine::StackSlotKind::IncomingArgument;
    slot.size = size;
    slot.alignment = std::min({std::bit_floor(size), facts_.stack_alignment,
                               offset == 0 ? 16U : (offset & (~offset + 1U))});
    slot.location = location;
    slot.name = "$incoming." + std::to_string(offset);
    result_.incoming_arguments.emplace_back(slot.id, offset);
    function.stack_slots.push_back(std::move(slot));
    return function.stack_slots.back().id;
}

void FunctionSelector::lower_variadic_state(const mir::ManagedValue& item) {
    if (item.variadic_state.value >= abi_->variadic_states.size()) {
        diagnostics_.error(item.location, std::string(facts_.name) + " variadic state has no ABI model state");
        return;
    }
    const auto resolved = variadic_state_value(
        abi_->variadic_states[item.variadic_state.value],
        layout_->call.named_cursors, layout_->call.variadic_stack_offset);
    if (resolved.base == VariadicStateBase::None) {
        constant(reg(item.id), static_cast<std::uint64_t>(resolved.offset));
        return;
    }
    machine::StackSlotId slot;
    auto offset = resolved.offset;
    if (resolved.base == VariadicStateBase::IncomingArguments) {
        // Exhausting a register bank closes its cursor. Later named
        // arguments can still extend the stack beyond that position.
        if (abi_->variadic_home_base < 0 && offset >= 0 &&
            abi_->variadic_states[item.variadic_state.value].kind == AbiVariadicStateKind::CursorAddress)
            offset = std::max(offset, static_cast<std::int64_t>(layout_->call.variadic_stack_offset));
        if (offset < 0) {
            if (offset < abi_->variadic_home_base || abi_->variadic_home_bank.empty() ||
                !abi_->variadic_save_banks.empty()) {
                unsupported(item.location, "this variadic home area below the incoming arguments");
                return;
            }
            if (!variadic_save_) {
                variadic_save_ = temporary_slot(static_cast<unsigned>(-abi_->variadic_home_base),
                    abi_->stack_alignment, "$variadic.home", item.location);
                result_.function.stack_slots[variadic_save_->value].kind = machine::StackSlotKind::IncomingArgument;
            }
            slot = *variadic_save_;
            offset -= abi_->variadic_home_base;
        } else {
            slot = incoming_slot(static_cast<std::uint32_t>(offset), word_bits_ / 8U, item.location);
            offset = 0;
        }
    } else {
        if (!variadic_save_) {
            variadic_save_ = temporary_slot(
                static_cast<std::uint32_t>(variadic_save_area_size(*abi_)),
                abi_->variadic_save_alignment, "$variadic.save", item.location);
        }
        slot = *variadic_save_;
    }
    auto instruction = target(facts_.stack_address);
    instruction.defs = {reg(item.id)};
    instruction.operands = {machine::StackSlotOperand{slot, static_cast<std::int32_t>(offset), machine::IntegerMode{word_bits_}}};
    emit(std::move(instruction));
}

void FunctionSelector::save_variadic_registers(const hir::Function& entity) {
    if (!variadic_save_) return;
    std::vector<Instruction> saves;
    const auto home = result_.function.stack_slots[variadic_save_->value].kind ==
                      machine::StackSlotKind::IncomingArgument;
    const auto banks = home ? std::span<const std::string>(&abi_->variadic_home_bank, 1) :
                              std::span<const std::string>(abi_->variadic_save_banks);
    for (const auto& name : banks) {
        const auto bank = std::find_if(abi_->banks.begin(), abi_->banks.end(),
            [&](const AbiRegisterBank& candidate) { return candidate.canonical_name == name; });
        if (bank == abi_->banks.end()) continue;
        const auto bytes = bank->register_bits / 8U;
        const auto base = home ? 0 : variadic_save_bank_offset(*abi_, name);
        for (std::size_t index = 0; index < bank->arguments.size(); ++index) {
            const auto physical = facts_.unit(bank->arguments[index]);
            if (!physical) {
                unsupported(entity.location, "this variadic register-save bank");
                return;
            }
            const auto opcode = variadic_save(*physical, bank->register_bits, entity.location);
            if (!opcode) {
                if (diagnostics_.errors()) return;
                continue;
            }
            auto instruction = target(*opcode);
            instruction.location = entity.location;
            const auto data = hard_register(*physical, bank->register_bits);
            instruction.uses = {data};
            instruction.operands = {register_operand(data), machine::StackSlotOperand{
                *variadic_save_, static_cast<std::int32_t>(base + index * bytes), data.mode}};
            instruction.may_store = true;
            saves.push_back(std::move(instruction));
        }
    }
    block_->instructions.insert(block_->instructions.begin(),
                                std::make_move_iterator(saves.begin()),
                                std::make_move_iterator(saves.end()));
}

void FunctionSelector::prepare_returned_cells() {
    returned_channels_.clear();
    cell_initials_.clear();
    block_cells_.clear();
    vanishing_values_.clear();
    cell_inputs_.clear();
    cell_definitions_.clear();
    cell_loads_.clear();
    cell_outputs_.clear();
    shared_cells_.clear();
    const auto& entity = hir_.function(source_->source);
    for (const auto& name : entity.dynamic_outputs) {
        if (name.empty()) continue;
        if (const auto physical = facts_.unit(name)) {
            result_.result_registers.push_back(*physical);
        }
    }
    std::unordered_set<std::uint32_t> channels;
    for (const auto& item : source_->values) {
        if (item.kind == mir::ValueKind::Parameter &&
            planned_output(entity, item.parameter_index) &&
            item.parameter_index < entity.parameters.size()) {
            const auto& parameter = entity.parameters[item.parameter_index];
            returned_channels_.emplace(item.id.value, item.parameter_index);
            if (parameter.mode == ParameterMode::InOut) {
                cell_initials_.emplace(item.parameter_index,
                                       new_register(type_bits(hir_, parameter.type)));
            }
        }
        if (item.kind != mir::ValueKind::Call || !item.callee) continue;
        const auto& callee = hir_.function(*item.callee);
        for (std::size_t index = 0; index < item.call_arguments.size(); ++index) {
            const auto& channel = item.call_arguments[index].cell;
            if (planned_output(callee, index) && channel) channels.insert(channel->value);
        }
    }
    for (const auto& block : source_->blocks) {
        std::unordered_map<std::uint32_t, std::uint32_t> copied_in;
        std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::size_t>> called;
        for (const auto id : block.values) {
            const auto& item = value(id);
            if (item.kind == mir::ValueKind::Store && item.slot &&
                channels.contains(item.slot->value)) {
                copied_in[item.slot->value] = id.value;
                vanishing_values_.insert(id.value);
            } else if (item.kind == mir::ValueKind::Load && item.slot &&
                       channels.contains(item.slot->value)) {
                if (const auto found = called.find(item.slot->value); found != called.end()) {
                    cell_loads_.emplace(id.value, found->second);
                }
            } else if (item.kind == mir::ValueKind::Call && item.callee) {
                const auto& callee = hir_.function(*item.callee);
                for (std::size_t index = 0; index < item.call_arguments.size(); ++index) {
                    const auto& channel = item.call_arguments[index].cell;
                    if (!planned_output(callee, index) || !channel) continue;
                    if (const auto found = copied_in.find(channel->value);
                        found != copied_in.end()) {
                        cell_inputs_.emplace(std::pair{id.value, index},
                                             value(mir::ValueId{found->second}).operands.front());
                        copied_in.erase(found);
                    }
                    called[channel->value] = {id.value, index};
                }
            }
        }
    }
    // A call defines the value of its cell's only copy-out itself.
    std::map<std::pair<std::uint32_t, std::size_t>, std::vector<std::uint32_t>> copies;
    for (const auto& [load, call] : cell_loads_) copies[call].push_back(load);
    for (const auto& [call, loads] : copies) {
        if (loads.size() != 1) {
            shared_cells_.insert(call);
            continue;
        }
        cell_definitions_.emplace(call, mir::ValueId{loads.front()});
        cell_loads_.erase(loads.front());
        vanishing_values_.insert(loads.front());
    }
    // Nothing addresses a vanished channel, whose slot stays, elided,
    // only so that slots keep MIR's numbering.
    for (const auto slot : channels) {
        if (slot < result_.function.stack_slots.size()) {
            result_.function.stack_slots[slot].elided = true;
        }
    }
}

std::vector<std::uint32_t> FunctionSelector::result_registers() const {
    std::vector<std::uint32_t> registers;
    for (const auto& result : layout_->results) {
        if (result.indirect) continue;
        for (const auto& piece : result.pieces)
            if (piece.location.kind == LocationKind::Register)
                if (const auto unit = facts_.unit(piece.location.reg)) registers.push_back(*unit);
    }
    return registers;
}

// --- Blocks ---

void FunctionSelector::lower_block(const mir::ManagedBlock& block) {
    auto& function = result_.function;
    machine::Block target;
    target.id = {block.id.value};
    target.location = block.location;
    target.label = "mir.bb." + std::to_string(block.id.value);
    target.reachable = true;
    for (const auto predecessor : block.predecessors) {
        target.predecessors.push_back({predecessor.value});
    }
    for (const auto successor : block.terminator.successors) {
        target.successors.push_back({successor.value});
    }
    function.blocks.push_back(std::move(target));
    function.layout.push_back({block.id.value});
    block_ = &function.blocks.back();
    tail_call_ = false;
    sibling_candidate_ = options_.optimize_sibling_calls && prefer_sibling_call() ? returned_call(block) : std::nullopt;
    block_cells_.clear();
    if (debug_selection_) debug_selection_->begin_block(block, *block_);
    // The instructions selected for a value, which the next value or
    // the terminator follows.
    std::size_t marked = 0;
    std::optional<mir::ValueId> previous;
    const auto selected = [&] {
        if (!debug_selection_) return;
        debug_selection_->mark(block_->instructions, marked, previous);
        if (previous) debug_selection_->after_value(*previous);
        marked = block_->instructions.size();
    };
    for (const auto id : block.values) {
        selected();
        previous = id;
        const auto& item = value(id);
        location_ = item.location;
        site_ = item.inline_site;
        // A returned cell's copy-in and only copy-out vanish, and its
        // copy-out names the cell that the block's return delivers.
        if (vanishing_values_.contains(id.value)) continue;
        if (item.kind == mir::ValueKind::PointerStore && item.operands.size() == 2) {
            if (const auto found = returned_channels_.find(item.operands.front().value);
                found != returned_channels_.end()) {
                block_cells_[found->second] = item.operands[1];
                continue;
            }
        }
        if (tail_call_) {
            // A tail transfer leaves the frame; what follows it in MIR
            // ends the lifetimes of its slots.
            if (item.kind == mir::ValueKind::LifetimeEnd) continue;
        }
        if (absorbed(id)) continue;
        if (item.kind != mir::ValueKind::Phi && !pending_phi_copies_.empty()) {
            flush_phi_copies();
        }
        if (lower_carry(id)) continue;
        const auto first = block_->instructions.size();
        lower_value(item);
        // A floating operation that may raise a trapped exception runs
        // only where the source runs it, and under `strict` stays there
        // even when its result is unused.
        const bool speculated = mir::traps_where_speculated(
            item, *source_, hir_, options_.floating_environment);
        const bool in_place =
            mir::traps_in_place(item, *source_, hir_, options_.floating_environment);
        Instruction* access = nullptr;
        unsigned memory_instructions = 0;
        for (auto at = first; at < block_->instructions.size(); ++at) {
            auto& instruction = block_->instructions[at];
            if (instruction.may_load || instruction.may_store) {
                access = &instruction;
                ++memory_instructions;
            }
            if (instruction.kind == machine::InstructionKind::Target) {
                instruction.may_trap = instruction.may_trap || speculated;
                instruction.has_side_effects = instruction.has_side_effects || in_place;
            }
        }
        if (accesses_ && memory_instructions == 1 && !access->has_side_effects) {
            auto memory = accesses_->access(item);
            using Base = mir::MemoryAddress::Base;
            if (memory) {
                const auto& address = memory->address;
                const auto origin = address.origin.value_or(std::pair{address.base, address.id});
                if (origin.first == Base::Slot && !source_->slots[origin.second].result)
                    access->memory = std::move(memory);
            }
        }
    }
    selected();
    location_ = block.terminator.location;
    site_ = block.terminator.inline_site;
    if (!pending_phi_copies_.empty()) flush_phi_copies();
    if (tail_call_ && block.terminator.kind == mir::TerminatorKind::Branch) {
        Instruction terminal;
        terminal.kind = machine::InstructionKind::Return;
        emit(std::move(terminal));
        forwarded_returns_.push_back(block_->id);
    } else {
        lower_terminator(block.terminator);
        if (!exit_registers_.empty())
            for (const auto name : exit_registers_[block.id.value])
                if (const auto unit = facts_.unit(name))
                    block_->instructions.back().uses.push_back(hard_register(*unit, find_register(target_, name)->bits));
    }
    if (debug_selection_) debug_selection_->mark(block_->instructions, marked);
}

std::optional<mir::ValueId> FunctionSelector::returned_call(const mir::ManagedBlock& block) const {
    const auto& end = block.terminator;
    // A forwarded record ends with the address of the result object.
    // Its register is the one captured on entry, with no work after the call.
    const auto last = std::ranges::find_if(block.values | std::views::reverse, [&](mir::ValueId id) {
        return value(id).kind != mir::ValueKind::LifetimeEnd &&
               !(end.in_memory && end.value == id && value(id).kind == mir::ValueKind::SlotAddress);
    });
    if (last == block.values.rend() || value(*last).kind != mir::ValueKind::Call) return {};
    if (end.in_memory) {
        const auto& address = value(*end.value);
        if (end.kind == mir::TerminatorKind::Return && address.kind == mir::ValueKind::SlotAddress &&
            source_->slots[address.slot->value].result && value(*last).slot == address.slot) return *last;
        return {};
    }
    // A function without a result drops the call's.
    const auto result = has_result(value(*last)) && !is_void(hir_, hir_.function(source_->source).result_type)
        ? std::optional(*last) : std::nullopt;
    if (end.kind == mir::TerminatorKind::Return)
        return end.value == result ? std::optional(*last) : std::nullopt;
    if (end.kind != mir::TerminatorKind::Branch || end.successors.size() != 1) return {};
    const auto& tail = source_->blocks[end.successors.front().value];
    if (tail.terminator.kind != mir::TerminatorKind::Return || tail.id == source_->entry ||
        std::ranges::any_of(source_->labels, [&](const auto& label) { return label.block == tail.id; }))
        return {};
    if (tail.values.empty())
        return tail.terminator.value == result ? std::optional(*last) : std::nullopt;
    if (!result || tail.values.size() != 1 || tail.terminator.value != tail.values.front()) return {};
    const auto& phi = value(tail.values.front());
    if (phi.kind == mir::ValueKind::Phi && std::ranges::any_of(phi.incoming, [&](const auto& edge) {
            return edge.predecessor == block.id && edge.value == *last;
        })) return *last;
    return {};
}

void FunctionSelector::lower_label_address(const mir::ManagedValue& item) {
    const auto* entity = item.label ? &hir_.labels.at(item.label->value) : nullptr;
    if (entity && (entity->is_global || entity->owner != source_->source)) {
        const auto symbol = entity->is_global ? entity->link_symbol
                                              : hir::local_label_symbol(hir_, *entity);
        symbol_address(reg(item.id),
                       {symbol, 0, true, std::nullopt, entity->owner, entity->id},
                       std::nullopt);
        return;
    }
    const auto found = std::find_if(source_->labels.begin(), source_->labels.end(),
                                    [&](const mir::ManagedLabel& label) {
                                        return item.label && label.label == *item.label;
                                    });
    if (found == source_->labels.end()) {
        diagnostics_.error(item.location, std::string(facts_.name) + " label address has no target block");
        return;
    }
    block_address(reg(item.id), found->block.value);
}

const hir::Function* FunctionSelector::naked_jump(const mir::ManagedTerminator& terminator) const {
    if (terminator.kind != mir::TerminatorKind::IndirectBranch || !terminator.successors.empty() ||
        !terminator.value || !hir_.function(source_->source).naked) return nullptr;
    const auto& address = source_->values[terminator.value->value];
    return address.kind == mir::ValueKind::FunctionAddress && address.callee
               ? &hir_.function(*address.callee) : nullptr;
}

void FunctionSelector::naked_tail_inputs(const hir::Function& callee, SourceLocation location, Instruction& jump) {
    const auto* abi = abi_model(callee.abi, target_);
    const auto signature = hir::call_signature(hir_, callee.id, {});
    const auto layout = abi ? classify_function(hir_, callee, subtarget_, *abi) : std::nullopt;
    if (!signature || !layout) {
        diagnostics_.error(location, "cannot classify the naked tail callee's interface");
        return;
    }
    if (const auto hidden = naked_tail_hidden_input(layout->call); !hidden.empty()) {
        diagnostics_.error(location, "musttail in a naked function cannot supply the implicit ABI "
                                     "value in '" + std::string(hidden) + "'");
        return;
    }
    const auto popped = hir::manual_interface(*signature) && signature->stack_cleanup == "callee"
        ? layout->call.outgoing_area_size : 0;
    if (const auto failure = tail_stack_failure(*abi_, layout_->call, popped_bytes_, *abi, layout->call, popped);
        !failure.empty()) {
        diagnostics_.error(location, "musttail in a naked function cannot reach '" + callee.source_name +
                                     "': " + std::string(failure));
        return;
    }
    const auto& caller = hir_.function(source_->source);
    const auto separate = [&](const hir::Function& f) {
        return f.mergeable || (!f.section && own_section(f, options_));
    };
    // A branch to a replaceable symbol or across independently placed
    // sections can go through a PLT entry or a range-extension veneer.
    const bool veneer = !callee.definition || callee.weak ||
        (callee.visibility == hir::SymbolVisibility::Default && preemptible(callee, options_)) ||
        (options_.code_model != CodeModel::Tiny && caller.id != callee.id &&
         (caller.section != callee.section || separate(caller) || separate(callee)));
    for (const auto& arg : layout->call.arguments) {
        for (const auto& piece : arg.pieces) {
            if (piece.location.kind != LocationKind::Register) continue;
            if (const auto unit = facts_.unit(piece.location.reg)) {
                if (veneer && std::ranges::find(facts_.branch_scratch, *unit) != facts_.branch_scratch.end()) {
                    diagnostics_.error(location, "naked musttail argument in " + piece.location.reg +
                        " may be overwritten by a linker veneer or PLT entry");
                    return;
                }
                jump.uses.push_back(hard_register(*unit, piece.value_bits));
            }
        }
    }
}

void FunctionSelector::expose_indirect_phi_edges() {
    using Id = machine::BlockId;
    using Kind = machine::InstructionKind;
    auto& function = result_.function;
    const auto original = function.blocks.size();
    const auto has_phi = [&](Id id) {
        return std::ranges::any_of(function.blocks[id.value].instructions,
            [&](const auto& instruction) { return instruction.opcode == facts_.phi; });
    };
    for (std::uint32_t index = 0; index < original; ++index) {
        auto& origin = function.blocks[index];
        if (origin.instructions.empty() || origin.instructions.back().kind != Kind::IndirectBranch ||
            std::ranges::none_of(origin.successors, has_phi)) continue;
        auto jump = std::move(origin.instructions.back());
        origin.instructions.pop_back();
        const auto inputs = std::move(origin.successors);
        const auto target_register = jump.uses.front();
        const Id from{index};
        auto predecessor = from;
        std::vector<Id> leftover;
        std::vector<Id> inserted;
        const auto retarget_phi = [&](Id destination, Id replacement) {
            auto& block = function.blocks[destination.value];
            std::ranges::replace(block.predecessors, from, replacement);
            for (auto& phi : block.instructions) {
                if (phi.opcode != facts_.phi) continue;
                for (auto& operand : phi.operands) {
                    if (auto* edge = std::get_if<machine::BlockOperand>(&operand);
                        edge && edge->target == from) edge->target = replacement;
                }
            }
        };
        location_ = jump.location;
        site_ = jump.inline_site;
        for (const auto destination : inputs) {
            if (!has_phi(destination)) {
                leftover.push_back(destination);
                continue;
            }
            block_ = &function.blocks[predecessor.value];
            const Id next{static_cast<std::uint32_t>(function.blocks.size())};
            auto branch = jump;
            branch.kind = Kind::ConditionalBranch;
            branch.operands.clear();
            branch.uses.clear();
            branch_on_label(target_register, destination.value, branch);
            branch.operands.push_back(block_operand(destination.value));
            branch.operands.push_back(block_operand(next.value));
            emit(std::move(branch));
            block_->successors = {destination, next};
            retarget_phi(destination, predecessor);
            machine::Block fallback;
            fallback.id = next;
            fallback.location = jump.location;
            fallback.reachable = block_->reachable;
            fallback.origins = block_->origins;
            fallback.predecessors = {predecessor};
            function.blocks.push_back(std::move(fallback));
            inserted.push_back(next);
            predecessor = next;
        }
        auto& fallback = function.blocks[predecessor.value];
        jump.operands.resize(1);
        for (const auto destination : leftover) {
            jump.operands.push_back(block_operand(destination.value));
            retarget_phi(destination, predecessor);
        }
        fallback.successors = std::move(leftover);
        fallback.instructions.push_back(std::move(jump));
        const auto at = std::ranges::find(function.layout, from);
        function.layout.insert(at + 1, inserted.begin(), inserted.end());
    }
}

// --- Parameters ---

void FunctionSelector::lower_parameter(const mir::ManagedValue& item) {
    const auto& arguments = layout_->call.arguments;
    if (item.parameter_index >= arguments.size()) {
        diagnostics_.error(item.location, std::string(facts_.name) + " parameter has no ABI placement");
        return;
    }
    const auto& assignment = arguments[item.parameter_index];
    // A parameter that the plan leaves unread, and an `out` one whose
    // cell the function returns, arrive nowhere.
    const auto& entity = hir_.function(source_->source);
    if (!item.slot && !uses_[item.id.value] && is_vector(hir_, item.type) &&
        !hir::manual_interface(entity) && !entity.naked &&
        entity.parameters[item.parameter_index].mode == ParameterMode::In) return;
    if (assignment.pieces.empty() || planned_unread(entity, item.parameter_index) ||
        (planned_output(entity, item.parameter_index) &&
         item.parameter_index < entity.parameters.size() &&
         entity.parameters[item.parameter_index].mode == ParameterMode::Out)) {
        return;
    }
    // An `inout` one whose cell the function returns arrives as the
    // cell's initial value.
    if (const auto found = cell_initials_.find(item.parameter_index);
        found != cell_initials_.end()) {
        const auto& piece = assignment.pieces.front();
        const auto physical = transport_register(piece.location.reg, item.location);
        if (physical) capture_into(found->second, *physical, &piece);
        return;
    }
    if (!parameter_outputs_.empty() && !item.slot && !item.parameter_address &&
        !item.parameter_byte_offset && assignment.pieces.size() == 1 &&
        (assignment.indirect || assignment.pieces.front().location.kind == LocationKind::Stack) &&
        (entity.parameters[item.parameter_index].mode != ParameterMode::In ||
         manual_register(entity.parameters[item.parameter_index].physical_location))) {
        memory_value(item.id, incoming_endpoint(assignment.pieces.front()), true);
        return;
    }
    if (item.slot) {
        lower_aggregate_parameter(item, assignment, {item.slot->value});
        return;
    }
    if (item.parameter_address) {
        const auto& first = assignment.pieces.front();
        if (assignment.indirect) {
            const auto address = incoming_piece(first, word_bits_, item.location);
            if (address) copy(reg(item.id), *address);
        } else if (first.location.kind == LocationKind::Register) {
            // The frame reserves just the register prefix immediately below
            // the incoming stack words. All later accesses use one address.
            const auto stack = std::ranges::find_if(assignment.pieces, [](const ValuePiece& piece) {
                return piece.location.kind == LocationKind::Stack;
            });
            const auto bytes = stack->value_bit_offset / 8U;
            const auto slot = temporary_slot(bytes, std::min(facts_.stack_alignment, offset_alignment(bytes)),
                                             "$record.home", item.location);
            result_.function.stack_slots[slot.value].kind = machine::StackSlotKind::IncomingArgument;
            for (auto part = assignment.pieces.begin(); part != stack; ++part) {
                const auto data = incoming_piece(*part, word_bits_, item.location);
                if (!data) return;
                store(*data, Address::in_slot(slot, part->value_bit_offset / 8U), word_bits_ / 8U);
            }
            copy(reg(item.id), slot_address(slot, 0));
        } else {
            const auto slot = incoming_slot(static_cast<unsigned>(callee_stack_offset(first, *abi_)),
                                            aggregate_bytes(entity.parameters[item.parameter_index].type), item.location);
            incoming_records_.emplace(item.id.value, slot);
            copy(reg(item.id), slot_address(slot, 0));
        }
        return;
    }
    if (const auto it = vector_parts_.find(item.id.value);
        it != vector_parts_.end() && !assignment.indirect && !item.slot) {
        // Read a contiguous incoming image where it is, including when
        // the ABI names its constituent words separately.
        const auto begin = item.parameter_byte_offset.value_or(0) * 8;
        const auto end = begin + bits_of(item.id);
        const auto* first = record_parameter_piece(assignment.pieces, begin / 8, 1, nullptr, item.location);
        if (first && first->location.kind == LocationKind::Stack) {
            const auto offset = callee_stack_offset(*first, *abi_) + (begin - first->value_bit_offset) / 8;
            auto next = begin;
            for (const auto& p : assignment.pieces) {
                if (p.value_bit_offset + p.value_bits <= begin) continue;
                if (p.location.kind != LocationKind::Stack || p.indirect_value_bits ||
                    p.value_bit_offset > next || (next - p.value_bit_offset) % 8 ||
                    callee_stack_offset(p, *abi_) + (next - p.value_bit_offset) / 8 != offset + (next - begin) / 8)
                    break;
                next = p.value_bit_offset + p.value_bits;
                if (next >= end) {
                    const auto slot = incoming_slot(static_cast<unsigned>(offset), bits_of(item.id) / 8, item.location);
                    vector_memory(item.id, Address::in_slot(slot), true,
                                  std::min(facts_.stack_alignment, offset_alignment(offset)));
                    return;
                }
            }
        }
        if (item.parameter_byte_offset) {
            std::vector<std::pair<Register, const ValuePiece*>> words;
            for (const auto& p : assignment.pieces) {
                if (p.value_bit_offset < begin || p.value_bit_offset >= end) continue;
                const auto word = incoming_piece(p, word_bits_, item.location);
                if (!word) return;
                words.emplace_back(*word, &p);
            }
            compose_vector(it->second.front(), words);
            return;
        }
    }
    if (item.parameter_byte_offset) {
        // A whole register piece, or an incoming stack unit read at its use.
        const auto offset = *item.parameter_byte_offset;
        const auto bits = type_bits(hir_, item.type);
        const auto* piece = record_parameter_piece(assignment.pieces, offset, 1, &diagnostics_,
                                                   item.location);
        if (!piece) return;
        if (piece->location.kind == LocationKind::Stack) {
            const auto bytes = (bits + 7U) / 8U;
            const auto slot = incoming_slot(static_cast<std::uint32_t>(
                callee_stack_offset(*piece, *abi_) + offset - piece->value_bit_offset / 8U),
                bytes, item.location);
            load_bytes(reg(item.id), Address::in_slot(slot), bytes,
                       is_signed_integer(hir_, item.type), false);
        } else if (const auto physical = facts_.unit(piece->location.reg);
                   physical && facts_.floating(*physical)) {
            // The unit's fmov dies where its reads take the floating
            // register.
            const auto destination = reg(item.id);
            const auto unit = floating_register(destination) ? destination : new_floating(bits);
            capture_into(unit, *physical);
            if (unit != destination) move(destination, unit);
        } else if (const auto part = incoming_piece(*piece, bits, item.location)) {
            copy(reg(item.id), *part);
        }
        return;
    }

    if (const auto found = aggregates_.find(item.id.value); found != aggregates_.end()) {
        lower_aggregate_parameter(item, assignment, found->second);
        return;
    }
    if (const auto parts = vector_parts_.find(item.id.value); parts != vector_parts_.end()) {
        if (whole_indirect(assignment, bits_of(item.id))) {
            const auto address = incoming_piece(assignment.pieces.front(), word_bits_, item.location);
            if (address) vector_memory(item.id, Address::at(*address), true, aggregate_alignment(item.type));
        } else if (vector_word_pieces(item.id, assignment)) {
            std::vector<std::pair<Register, const ValuePiece*>> words;
            for (const auto& piece : assignment.pieces) {
                const auto word = incoming_piece(piece, word_bits_, item.location);
                if (!word) return;
                words.emplace_back(*word, &piece);
            }
            compose_vector(parts->second.front(), words);
        } else if (vector_register_pieces(item.id, assignment)) {
            for (const auto& piece : assignment.pieces)
                capture_into(parts->second[piece.value_bit_offset / facts_.vector_bits], *facts_.unit(piece.location.reg));
        } else {
            const auto slot = vector_slot(item.id, false);
            lower_aggregate_parameter(item, assignment, slot);
            vector_memory(item.id, Address::in_slot(slot), true, vector_slot_alignment());
        }
        return;
    }
    if (whole_indirect(assignment, bits_of(item.id))) {
        const auto address = incoming_piece(assignment.pieces.front(), word_bits_, item.location);
        if (address) memory_value(item.id, Address::at(*address), true);
        return;
    }
    if (assignment.indirect) {
        unsupported(item.location, "parameters that the ABI passes by reference");
        return;
    }
    const auto targets = chunks(item.id);
    // One piece for the whole value goes straight to its register.
    const bool whole = targets.size() == 1 && assignment.pieces.size() == 1 &&
                       assignment.pieces.front().value_bit_offset == 0;
    std::vector<std::pair<Register, const ValuePiece*>> parts;
    for (const auto& piece : assignment.pieces) {
        const auto bits = std::min(word_bits_, std::max<unsigned>(piece.value_bits, 8));
        const auto to = whole ? targets.front() : new_register(bits);
        if (piece.location.kind == LocationKind::Register) {
            const auto physical = transport_register(piece.location.reg, item.location);
            if (!physical) return;
            capture_into(to, *physical, &piece);
        } else {
            const auto bytes = (to.mode.bits + 7U) / 8U;
            // The low bytes of a promoted value's carrier.
            const auto above = big_endian_ && piece.promotion != AbiExtensionKind::None &&
                                       piece.carrier_bits > to.mode.bits ? piece.carrier_bits / 8U - bytes : 0U;
            const auto slot = incoming_slot(
                static_cast<std::uint32_t>(callee_stack_offset(piece, *abi_)) + above, bytes,
                item.location);
            load_bytes(to, Address::in_slot(slot), bytes,
                       is_signed_integer(hir_, item.type), false);
        }
        parts.emplace_back(to, &piece);
    }
    if (!whole) compose(targets, parts);
}

void FunctionSelector::lower_aggregate_parameter(const mir::ManagedValue& item,
                                                 const ArgumentAssignment& assignment,
                                                 machine::StackSlotId slot) {
    const auto alignment = std::min(16U, aggregate_alignment(item.type));
    for (const auto& piece : assignment.pieces) {
        const auto offset = piece.value_bit_offset / 8U;
        if (piece.value_bit_offset % 8U != 0) {
            unsupported(item.location, "record pieces that do not start at a byte");
            return;
        }
        if (assignment.indirect) {
            const auto address = incoming_piece(piece, word_bits_, item.location);
            if (!address) return;
            copy_bytes(Address::in_slot(slot, offset), Address::at(*address),
                       (piece.indirect_value_bits + 7U) / 8U, alignment);
            continue;
        }
        if (piece.location.kind == LocationKind::Stack) {
            const auto bytes = (piece.value_bits + 7U) / 8U;
            const auto stack_offset =
                static_cast<std::uint32_t>(callee_stack_offset(piece, *abi_));
            const auto incoming = incoming_slot(stack_offset, bytes, item.location);
            copy_bytes(Address::in_slot(slot, offset), Address::in_slot(incoming), bytes,
                       std::min({result_.function.stack_slots[slot.value].alignment,
                                 offset_alignment(offset), offset_alignment(stack_offset)}));
            continue;
        }
        const auto bits = piece.value_bits > 64 ? 128U : piece.value_bits > 32 ? 64U : 32U;
        const auto aligned =
            std::min(result_.function.stack_slots[slot.value].alignment, offset_alignment(offset));
        if (bits == 128 && !floating_piece(piece, aligned)) {
            unsupported(item.location, "record pieces wider than 64 bits below their alignment");
            return;
        }
        // A whole s or d view is stored from its register.
        if (floating_piece(piece, aligned)) {
            const auto part = new_floating(bits);
            capture_into(part, *facts_.unit(piece.location.reg));
            store(part, Address::in_slot(slot, offset), bits / 8U, aligned);
            continue;
        }
        const auto part = incoming_piece(piece, bits, item.location);
        if (!part) return;
        store_piece(*part, Address::in_slot(slot, offset), piece.value_bits, aligned, false, piece.carrier_bits);
    }
}

std::optional<std::uint32_t> FunctionSelector::transport_register(const std::string& name,
                                                                  SourceLocation location) {
    const auto physical = facts_.unit(name);
    if (physical && facts_.transports(*physical)) return physical;
    unsupported(location, "ABI locations in this register");
    return std::nullopt;
}

void FunctionSelector::capture_into(Register to, std::uint32_t physical, const ValuePiece* piece) {
    auto into = to;
    if (piece && !facts_.floating(physical) && incoming_bits(*piece, to.mode.bits) != to.mode.bits) {
        into = new_register(incoming_bits(*piece, to.mode.bits));
    } else if (facts_.floating(physical) != floating_register(to)) {
        into = facts_.floating(physical) ? new_floating(to.mode.bits) : new_register(to.mode.bits);
    }
    Instruction capture;
    capture.kind = machine::InstructionKind::Copy;
    capture.location = location_;
    capture.inline_site = site_;
    capture.defs = {into};
    capture.uses = {hard_register(physical, into.mode.bits)};
    captures_.push_back(std::move(capture));
    if (into == to && (track_tail_inputs_ || !parameter_outputs_.empty()))
        incoming_units_.emplace(to.id, physical);
    if (into != to) move(to, into);
}

std::optional<Register> FunctionSelector::incoming_piece(const ValuePiece& piece, unsigned bits,
                                                         SourceLocation location) {
    const auto to = new_register(bits);
    if (piece.location.kind == LocationKind::Register) {
        const auto physical = transport_register(piece.location.reg, location);
        if (!physical) return std::nullopt;
        capture_into(to, *physical, &piece);
        return to;
    }
    const auto bytes = (bits + 7U) / 8U;
    const auto slot = incoming_slot(
        static_cast<std::uint32_t>(callee_stack_offset(piece, *abi_)), bytes, location);
    load_bytes(to, Address::in_slot(slot), bytes, false, false);
    return to;
}

Address FunctionSelector::record_source(mir::ValueId id) {
    if (const auto found = incoming_records_.find(id.value); found != incoming_records_.end())
        return Address::in_slot(found->second);
    return address_of(id, 8);
}

Address FunctionSelector::incoming_endpoint(const ValuePiece& piece) {
    if (piece.indirect_value_bits) {
        if (piece.location.kind == LocationKind::Register)
            return Address::at(*incoming_piece(piece, word_bits_, location_));
        // A tail call can reuse the stack slot carrying this address.
        const auto slot = incoming_slot(static_cast<unsigned>(callee_stack_offset(piece, *abi_)), word_bits_ / 8U, location_);
        const auto pointer = new_register(word_bits_);
        entry_code_.push_back(word_load(pointer, {slot, 0, machine::IntegerMode{word_bits_}}));
        return Address::at(pointer);
    }
    return Address::in_slot(incoming_slot(static_cast<unsigned>(callee_stack_offset(piece, *abi_)),
                                         (piece.value_bits + 7U) / 8U, location_));
}

bool FunctionSelector::floating_piece(const ValuePiece& piece, unsigned alignment) const {
    if (piece.location.kind != LocationKind::Register) return false;
    const auto physical = facts_.unit(piece.location.reg);
    return physical && facts_.floating(*physical) &&
           (piece.value_bits == 32 || piece.value_bits == 64 || piece.value_bits == 128) &&
           (alignment >= piece.value_bits / 8U ||
            (piece.value_bits == 128 && facts_.vector_bits == 64 &&
             subtarget_.memory_access_instructions(options_, {16, alignment, false, true})));
}

Register FunctionSelector::load_transported(const Address& address, const ValuePiece& piece,
                                            unsigned alignment) {
    // An under-aligned floating member can span two integer registers.
    // Assemble its halves as bits, without an unaligned FP access.
    if (piece.value_bits == 2 * word_bits_ && !floating_piece(piece, alignment) &&
        floating_piece(piece, 16)) {
        const auto first = load_piece(address, word_bits_, alignment);
        const auto second = load_piece(advanced(address, word_bits_ / 8, word_bits_ / 8), word_bits_, alignment);
        const auto to = new_floating(piece.value_bits);
        join_pair(to, big_endian_ ? second : first, big_endian_ ? first : second);
        return to;
    }
    if (piece.value_bits > 64 && !floating_piece(piece, alignment)) {
        unsupported(location_, "record pieces wider than 64 bits below their alignment");
        return new_register(word_bits_);
    }
    if (!floating_piece(piece, alignment))
        return load_piece(address, piece.value_bits, alignment, false, piece.carrier_bits);
    const auto to = new_floating(piece.value_bits);
    load_bytes(to, address, piece.value_bits / 8U, false, false, alignment);
    return to;
}

// --- Calls ---

void FunctionSelector::lower_call(const mir::ManagedValue& item) {
    const auto signature = hir::call_signature(hir_, item.callee, item.call_signature);
    const hir::Function* callee = item.callee ? &hir_.function(*item.callee) : nullptr;
    const auto* abi = signature ? abi_model(signature->abi, target_) : nullptr;
    if (!signature || !abi) {
        diagnostics_.error(item.location, "the callee's ABI has no " + std::string(facts_.name) + " model entry");
        return;
    }
    const bool manual = hir::manual_interface(*signature);
    if (item.must_tail && !hir_.function(source_->source).variadic_bindings.empty()) {
        unsupported(item.location, "[[musttail]] calls from functions with bound variadic state");
        return;
    }
    std::vector<hir::TypeId> actual;
    for (const auto& argument : item.call_arguments) actual.push_back(argument.type);
    ParameterOutputs outputs;
    auto classified = classify_call(hir_, subtarget_, *signature, *abi, actual, &outputs);
    // A direct call places what its callee's plan takes.
    if (classified && callee) apply_dynamic_plan(hir_, *callee, classified.layout);
    if (!classified ||
        classified.layout.call.arguments.size() != item.call_arguments.size()) {
        diagnostics_.error(item.location, "the " + std::string(facts_.name) + " ABI '" + abi->canonical_name +
                                              "' cannot place this call's arguments");
        return;
    }
    auto& layout = classified.layout;
    const bool tail_cells = item.must_tail && (manual || !parameter_outputs_.empty());
    if (tail_cells && !manual) {
        // An automatic output is a single incoming channel address.
        outputs.resize(signature->parameters.size());
        for (std::size_t i = 0; i < outputs.size(); ++i) {
            const auto& p = signature->parameters[i];
            if (p.mode == ParameterMode::In) continue;
            auto& arg = layout.call.arguments[i];
            if (arg.pieces.size() != 1 || (callee && planned_output(*callee, i))) {
                unsupported(item.location, "tail transfers through split output addresses");
                return;
            }
            arg.pieces.front().indirect_value_bits = type_bits(hir_, p.type);
            outputs[i] = arg.pieces.front();
            arg.indirect = true;
            if (p.mode == ParameterMode::Out) arg.pieces.clear();
        }
    }
    for (const auto& argument : item.call_arguments) {
        if (argument.value && !held(*argument.value)) return;
    }
    auto kept = callee && hir::fully_custom(hir_, *callee)
        ? preserved_by_function(register_file(*abi), subtarget_, options_, hir_, *callee, facts_)
        : call_preservation(*signature, *abi);
    for (const auto& output : outputs) {
        if (output && !output->indirect_value_bits && output->location.kind == LocationKind::Register)
            kept.preserved_bits[*facts_.unit(output->location.reg)] = 0;
    }
    if (const auto name = output_register(target_, signature->result_location))
        kept.preserved_bits[*facts_.unit(*name)] = 0;
    CallPreservation own;
    if (item.must_tail) {
        if (const auto failure = tail_layout_failure(*signature, *abi, layout); !failure.empty()) {
            diagnostics_.error(item.location, std::string(facts_.name) + " cannot satisfy musttail: " + std::string(failure));
            return;
        }
        own = preserved_by_function(register_file(*abi_), subtarget_, options_, hir_, hir_.function(source_->source), facts_);
        if (!(callee && callee->noreturn()) && !std::ranges::equal(own.preserved_bits, kept.preserved_bits,
                [](auto required, auto preserved) { return required <= preserved; })) {
            unsupported(item.location, "[[musttail]] calls whose callee preserves fewer register bits");
            return;
        }
    }
    const bool sibling = !manual && !(callee && callee->naked) && !item.must_tail && sibling_candidate_ == item.id &&
        std::ranges::none_of(item.call_arguments, &mir::CallArgument::prepared) &&
        can_sibling_call(item, *signature, *abi, layout, kept);
    const bool tail = item.must_tail || sibling;
    std::optional<machine::StackSlotId> argument_area;
    if (layout.call.outgoing_area_size != 0) {
        const auto size = static_cast<std::uint32_t>(layout.call.outgoing_area_size);
        argument_area = tail ? incoming_slot(0, size, item.location) : outgoing_slot(size, manual ? static_cast<unsigned>(layout.call.outgoing_area_alignment) : facts_.stack_alignment);
    }
    // Each argument piece's register, then stack stores before any
    // register placement, which no later instruction may overwrite.
    std::vector<Placement> placements;
    std::unordered_map<const ValuePiece*, Register> buffers;
    if (item.must_tail && !tail_record_buffers(item, layout.call, outputs, buffers)) return;
    std::vector<Register> delivered;
    if (tail_cells) {
        for (const auto& slot : source_->slots) {
            if (!slot.live_on_return || !slot.source_parameter || parameter_outputs_.empty()) continue;
            if (std::ranges::any_of(item.call_arguments, [&](const auto& arg) { return arg.cell == slot.id; }))
                continue;
            const auto& out = *parameter_outputs_[*slot.source_parameter];
            if (!out.indirect_value_bits) {
                const auto unit = facts_.unit(out.location.reg);
                if ((unit && (kept.preserved_bits[*unit] < out.value_bits ||
                              layout_uses_register(layout, out.location.reg))) ||
                    (!unit && out.location.stack_offset < layout.call.outgoing_area_size)) {
                    unsupported(item.location, "[[musttail]] calls that overwrite a delivered output");
                    return;
                }
            }
            deliver_cell(slot, out, delivered);
        }
    }
    std::size_t input = item.call_signature.has_value();
    for (std::size_t index = 0; index < item.call_arguments.size(); ++index) {
        const auto& argument = item.call_arguments[index];
        const auto& assignment = layout.call.arguments[index];
        if (argument.native_piece_count) {
            for (const auto& piece : assignment.pieces)
                placements.push_back({extend_record_piece(reg(item.operands[input++]), piece), &piece});
            continue;
        }
        input += argument.value.has_value();
        const bool forwarded = tail_cells && index < signature->parameters.size() &&
                               signature->parameters[index].mode != ParameterMode::In;
        if (forwarded || (manual && argument.cell && index < signature->parameters.size())) {
            const auto home = argument.cell ? Address::in_slot({argument.cell->value}) : Address::at(reg(*argument.value));
            const auto* out = outputs[index] ? &*outputs[index] : nullptr;
            std::optional<Register> channel;
            if (forwarded) {
                const ValuePiece* incoming = nullptr;
                if (argument.cell) {
                    const auto owner = *source_->slots[argument.cell->value].source_parameter;
                    incoming = &*parameter_outputs_[owner];
                }
                if (out->indirect_value_bits && (!incoming || incoming->indirect_value_bits ||
                                                   incoming->location.kind == LocationKind::Stack)) {
                    channel = incoming ? address_register(incoming_endpoint(*incoming)) : home.base;
                } else if (!incoming || !same_channel(*incoming, *out)) {
                    unsupported(item.location, "[[musttail]] calls with incompatible parameter output channels");
                    return;
                }
            }
            for (const auto* piece : argument_pieces(assignment)) {
                if (assignment.indirect) {
                    auto pointer = address_register(home);
                    if (channel && out && same_channel(*piece, *out)) {
                        if (argument.cell) copy_bytes(Address::at(*channel), home, aggregate_bytes(argument.type),
                                                      aggregate_alignment(argument.type));
                        pointer = *channel;
                    } else if (const auto found = buffers.find(piece); found != buffers.end()) {
                        copy_bytes(Address::at(found->second), advanced(home, piece->value_bit_offset / 8U, 8),
                                   (piece->indirect_value_bits + 7U) / 8U, aggregate_alignment(argument.type));
                        pointer = found->second;
                    }
                    placements.push_back({pointer, piece});
                    if (out && same_channel(*piece, *out)) out = nullptr;
                } else if (piece->location.kind == LocationKind::Stack) {
                    copy_bytes(Address::in_slot(*argument_area, static_cast<std::int64_t>(piece->location.stack_offset)),
                               advanced(home, piece->value_bit_offset / 8U, 8), (piece->value_bits + 7U) / 8U, aggregate_alignment(argument.type));
                } else {
                    const auto unit = *facts_.unit(piece->location.reg);
                    const auto source = advanced(home, piece->value_bit_offset / 8U, 8);
                    if (item.must_tail && own.preserved_bits[unit] >= piece->value_bits && argument.cell) {
                        const auto* stored = single_store(*argument.cell, item.id);
                        if (stored && forwarded_input(stored->id, *piece)) {
                            placements.push_back({hard_register(unit, piece->value_bits), piece});
                            continue;
                        }
                    }
                    placements.push_back({load_transported(source, *piece, 16), piece});
                }
            }
            if (out && out->indirect_value_bits)
                placements.push_back({channel ? *channel : address_register(home), out});
            continue;
        }
        if (argument.value) {
            const auto id = *argument.value;
            if (vector_word_pieces(id, assignment)) {
                const auto words = split_vector_words(vector_parts_.at(id.value).front());
                for (const auto& piece : assignment.pieces)
                    placements.push_back({words[piece.value_bit_offset / word_bits_], &piece});
                continue;
            }
            if (vector_register_pieces(id, assignment)) {
                for (const auto& piece : assignment.pieces)
                    placements.push_back({vector_parts_.at(id.value)[piece.value_bit_offset / facts_.vector_bits], &piece});
                continue;
            }
            if (vector_parts_.contains(id.value) && assignment.indirect && !item.must_tail) {
                const auto slot = vector_slot(id, true);
                for (const auto* piece : argument_pieces(assignment))
                    placements.push_back({slot_address(slot, piece->value_bit_offset / 8), piece});
                continue;
            }
            std::optional<machine::StackSlotId> slot;
            if (vector_parts_.contains(id.value)) slot = vector_slot(id, true);
            else if (const auto found = aggregates_.find(id.value); found != aggregates_.end()) slot = found->second;
            if (!slot && !argument.in_memory && whole_indirect(assignment, bits_of(id))) {
                const auto& pointer = assignment.pieces.front();
                if (const auto buffer = buffers.find(&pointer); buffer != buffers.end()) {
                    memory_value(id, Address::at(buffer->second), false);
                    placements.push_back({buffer->second, &pointer});
                } else if (!tail) {
                    const auto copy = temporary_slot(aggregate_bytes(argument.type), aggregate_alignment(argument.type),
                                                     "$argument.copy", item.location);
                    memory_value(id, Address::in_slot(copy), false);
                    for (const auto* piece : argument_pieces(assignment))
                        placements.push_back({slot_address(copy, 0), piece});
                } else {
                    unsupported(item.location, "by-address tail arguments without surviving copy storage");
                    return;
                }
                continue;
            }
            if (slot || argument.in_memory) {
                const auto source = slot ? Address::in_slot(*slot) : record_source(id);
                if (!aggregate_argument(item, argument, source, assignment, argument_area, buffers, placements)) return;
                continue;
            }
        }
        if (assignment.indirect) {
            unsupported(item.location, "arguments that the ABI passes by reference");
            return;
        }
        std::vector<Register> parts;
        // The cell that a callee returns: nothing for an `out` one, the
        // copy-in's value for an `inout` one.
        if (callee && planned_output(*callee, index) && index < callee->parameters.size()) {
            if (callee->parameters[index].mode == ParameterMode::Out) continue;
            const auto found = cell_inputs_.find({item.id.value, index});
            if (found == cell_inputs_.end()) {
                diagnostics_.error(item.location,
                                   std::string(facts_.name) + " call of a returned inout cell has no copy-in");
                return;
            }
            if (!held(found->second)) return;
            parts = chunks(found->second);
        } else if (argument.value) {
            if (argument_pieces(assignment).empty()) continue;
            parts = chunks(*argument.value);
            if (assignment.pieces.size() != 1 && parts.size() == 1 && !is_vector(hir_, argument.type))
                parts = split_bits(parts.front());
        } else if (argument.cell) {
            const auto address = new_register(word_bits_);
            auto instruction = target(facts_.stack_address);
            instruction.operands.push_back(
                machine::StackSlotOperand{{argument.cell->value}, 0, machine::IntegerMode{word_bits_}});
            instruction.defs.push_back(address);
            emit(std::move(instruction));
            parts = {address};
        } else {
            diagnostics_.error(item.location, std::string(facts_.name) + " call argument has no value");
            return;
        }
        for (const auto* part : argument_pieces(assignment)) {
            const auto& piece = *part;
            auto source = piece_of(parts, piece);
            if (!source) {
                unsupported(item.location, "ABI pieces that straddle words");
                return;
            }
            source = piece.location.kind == LocationKind::Register
                         ? extend_for_piece(*source, piece)
                         : promote(*source, piece);
            if (item.must_tail && piece.location.kind == LocationKind::Register) {
                const auto physical = facts_.unit(piece.location.reg);
                if (physical && own.preserved_bits[*physical] && argument.value &&
                    piece.value_bits <= own.preserved_bits[*physical] && forwarded_input(*argument.value, piece)) {
                    placements.push_back({hard_register(*physical, source->mode.bits), &piece});
                    continue;
                }
            }
            placements.push_back({*source, &piece});
        }
    }
    // A result in memory goes to its slot, whose addresses the call
    // passes.
    std::optional<machine::StackSlotId> result_slot;
    const bool vector_result = vector_parts_.contains(item.id.value);
    if (has_result(item) && !tail && layout.results.size() == 1) {
        if (const auto found = aggregates_.find(item.id.value); found != aggregates_.end()) result_slot = found->second;
        else if (vector_result && !vector_register_pieces(item.id, layout.results.front()) &&
                 !vector_word_pieces(item.id, layout.results.front()))
            result_slot = vector_slot(item.id, false);
    }
    const bool memory_result = !layout.results.empty() &&
        ((manual_register(signature->result_location) && (layout.results.front().indirect ||
          layout.results.front().pieces.front().location.kind == LocationKind::Stack)) ||
         (has_result(item) && !result_slot && whole_indirect(layout.results.front(), bits_of(item.id))));
    if (memory_result && !tail && layout.results.front().indirect && !result_slot)
        result_slot = temporary_slot(aggregate_bytes(item.type), aggregate_alignment(item.type), "$result", item.location);
    const bool in_place = item.slot && source_->slots[item.slot->value].result;
    if (result_slot && layout.results.front().indirect) {
        for (const auto& piece : layout.results.front().pieces) {
            const auto offset = piece.value_bit_offset / 8U;
            const auto pointer = in_place
                ? address_register(Address::at(result_addresses_.front().first, offset))
                : slot_address(*result_slot, static_cast<std::int32_t>(offset));
            placements.push_back({pointer, &piece});
        }
    }
    if (tail && !result_addresses_.empty()) {
        for (std::size_t index = 0; index < result_addresses_.size(); ++index)
            placements.push_back({result_addresses_[index].first, &layout.results.front().pieces[index]});
    }
    Instruction call;
    call.kind = machine::InstructionKind::Call;
    if (options_.debug_info && options_.debug_info->variables) call.debug_call = item.id;
    call.must_tail = item.must_tail;
    call.noreturn_call = callee && callee->noreturn();
    call.tail_transfer = sibling;
    call.has_side_effects = true;
    std::vector<std::pair<Register, Register>> implicit;
    for (const auto& value : layout.call.implicit_register_values) {
        if (implicit_argument(call, value.reg, value.value)) continue;
        const auto physical = facts_.unit(value.reg);
        if (!physical || facts_.floating(*physical) || !facts_.transports(*physical) || value.bits > word_bits_) {
            unsupported(item.location, "this variadic hidden register value");
            return;
        }
        if (item.must_tail && own.preserved_bits[*physical]) {
            unsupported(item.location,
                "[[musttail]] calls that pass arguments in registers the caller preserves");
            return;
        }
        implicit.emplace_back(hard_register(*physical, value.bits), constant(value.bits, value.value));
    }
    for (const auto& placement : placements) {
        if (placement.piece->location.kind != LocationKind::Stack) continue;
        // A promoted piece fills its carrier.
        const auto bits = placement.piece->promotion != AbiExtensionKind::None
                              ? placement.piece->carrier_bits
                              : placement.piece->value_bits;
        const auto bytes = (std::min<unsigned>(placement.source.mode.bits, bits) + 7U) / 8U;
        const auto address = Address::in_slot(
            *argument_area, static_cast<std::int64_t>(placement.piece->location.stack_offset));
        store(placement.source, address, bytes);
        block_->instructions.back().has_side_effects = true;
    }
    if (callee) {
        if (callee->returns_twice()) result_.function.calls_returns_twice = true;
        if (calls_through_register(*callee)) {
            const auto address = new_register(word_bits_);
            symbol_address(address, {callee->link_symbol, 0, true, std::nullopt, callee->id},
                           callee->fixed_address);
            call.operands.push_back(register_operand(address));
            call.uses.push_back(address);
            call.call_signature = item.call_signature;
        } else {
            call.operands.push_back(machine::SymbolOperand{callee->link_symbol, 0, true,
                                                           std::nullopt, callee->id});
            call.direct_callee = callee->id;
        }
    } else {
        const auto address = reg(item.operands.front());
        call.operands.push_back(register_operand(address));
        call.uses.push_back(address);
        call.call_signature = item.call_signature;
    }
    call.uses.insert(call.uses.end(), delivered.begin(), delivered.end());
    if (!tail && manual && signature->stack_cleanup == "callee" && layout.call.outgoing_area_size) {
        call.operands.push_back(immediate_operand(layout.call.outgoing_area_size));
        result_.function.frame.cfa_anchor_register = machine::PhysicalRegisterId{facts_.frame_pointer};
    }
    for (const auto& placement : placements) {
        if (placement.piece->location.kind != LocationKind::Register) continue;
        const auto physical = transport_register(placement.piece->location.reg, item.location);
        if (!physical) return;
        // The epilogue before a tail transfer restores the registers
        // the function's own ABI preserves.
        const auto destination = hard_register(*physical, placement.source.mode.bits);
        if (item.must_tail && own.preserved_bits[*physical] && placement.source != destination) {
            const auto entry = incoming_units_.find(placement.source.id);
            if (placement.source.kind == machine::RegisterKind::Virtual && entry != incoming_units_.end() &&
                entry->second == *physical && own.preserved_bits[*physical] >= placement.piece->value_bits) {
                call.uses.push_back(destination);
                continue;
            }
            unsupported(item.location,
                        "[[musttail]] calls that pass arguments in registers the caller "
                        "preserves");
            return;
        }
        if (placement.source != destination) move(destination, placement.source);
        call.uses.push_back(destination);
    }
    for (const auto& [destination, source] : implicit) {
        copy(destination, source);
        call.uses.push_back(destination);
    }
    append_clobbers(call, abi->call_clobbers);
    append_clobbers(call, signature->clobbers);
    // The result pieces' registers, which copies take after the call.
    std::vector<std::pair<Register, const ValuePiece*>> results;
    std::vector<std::pair<Register, Register>> record_results;
    const bool aggregate_result = result_slot.has_value();
    if (has_result(item) && held(item.id) && !tail) {
        if (layout.results.size() != 1) {
            unsupported(item.location, "results that the ABI returns in memory");
            return;
        }
        if (layout.results.front().indirect && !aggregate_result) {
            unsupported(item.location, "results that the ABI returns in memory");
            return;
        }
    }
    if (item.register_record_result()) {
        const auto found = record_captures_.find(item.id.value);
        const auto captures = found == record_captures_.end()
            ? std::span<const std::pair<unsigned, mir::ValueId>>{} : std::span(found->second);
        auto capture = captures.begin();
        const auto& pieces = layout.results.front().pieces;
        for (std::size_t index = 0; index < pieces.size(); ++index) {
            const auto physical = transport_register(pieces[index].location.reg, item.location);
            if (!physical) return;
            if (capture != captures.end() && capture->first == index) {
                const auto to = reg(capture++->second);
                const auto from = hard_register(*physical, facts_.floating(*physical) ? to.mode.bits :
                                                incoming_bits(pieces[index], to.mode.bits));
                call.defs.push_back(from);
                record_results.emplace_back(to, from);
            } else {
                call.defs.push_back(hard_register(*physical, std::max(32U, std::bit_ceil(pieces[index].value_bits))));
            }
        }
    } else if (memory_result || (aggregate_result && !tail && layout.results.front().indirect)) {
        // The callee writes the result to its slot.
    } else if (has_result(item) && held(item.id) && !tail) {
        const auto bits = aggregate_result ? word_bits_ : chunks(item.id).front().mode.bits;
        for (const auto& piece : layout.results.front().pieces) {
            if (piece.location.kind != LocationKind::Register) {
                unsupported(item.location, "results that the ABI returns in memory");
                return;
            }
            const auto physical = transport_register(piece.location.reg, item.location);
            if (!physical) return;
            // A whole vector, or a record's vector member.
            const bool whole = facts_.floating(*physical) &&
                              ((!aggregate_result && bits == facts_.vector_bits && piece.value_bits == facts_.vector_bits) ||
                               (aggregate_result && piece.value_bits == facts_.vector_bits) || (vector_result && !aggregate_result && bits == facts_.vector_bits));
            auto view_bits = whole ? facts_.vector_bits : std::min(bits, word_bits_);
            if (vector_result && !result_slot && facts_.floating(*physical)) {
                // The register view can be wider than the payload (paired singles).
                const auto mode = vector_parts_.at(item.id.value).front().mode;
                if (mode.bits > facts_.vector_bits) view_bits = mode.bits;
            }
            const auto view = hard_register(*physical, facts_.floating(*physical) ? view_bits :
                                            incoming_bits(piece, view_bits));
            call.defs.push_back(view);
            results.emplace_back(view, &piece);
        }
    }
    if (tail) {
        tail_call_ = true;
        if (std::holds_alternative<machine::RegisterOperand>(call.operands.front())) {
            using C = machine::OperandConstraint;
            call.constraints.push_back({C::Role::Use, 0, C::Kind::Subset, 0, {}});
        }
    }
    // The registers of the cells that the callee returns.
    std::vector<std::pair<std::size_t, Register>> cells;
    if (callee && returns_cells(*callee)) {
        for (std::size_t index = 0; index < item.call_arguments.size(); ++index) {
            const auto name = planned_output(*callee, index);
            if (!name || index >= callee->parameters.size()) continue;
            const auto physical = transport_register(std::string{*name}, item.location);
            if (!physical) return;
            const auto bits = type_bits(hir_, callee->parameters[index].type);
            const auto view = hard_register(*physical, bits);
            call.defs.push_back(view);
            cells.emplace_back(index, view);
        }
    }
    for (const auto& output : outputs) {
        if (output && !output->indirect_value_bits && output->location.kind == LocationKind::Register)
            call.defs.push_back(hard_register(*facts_.unit(output->location.reg), output->value_bits));
    }
    for (std::size_t unit = 0; unit < kept.preserved_bits.size(); ++unit) {
        if (kept.preserved_bits[unit]) call.call_preserved_views.push_back(
            machine::Register::physical_register({static_cast<std::uint32_t>(unit)}, {kept.preserved_bits[unit]}));
    }
    emit(std::move(call));
    if (tail) return;
    for (const auto& [to, from] : record_results) move(to, from);
    for (std::size_t i = 0; i < outputs.size(); ++i) {
        if (!outputs[i] || outputs[i]->indirect_value_bits || !item.call_arguments[i].cell) continue;
        const auto& piece = *outputs[i];
        const auto cell = Address::in_slot({item.call_arguments[i].cell->value});
        if (piece.location.kind == LocationKind::Stack) {
            copy_bytes(cell, Address::in_slot(*argument_area, static_cast<std::int64_t>(piece.location.stack_offset)),
                       (piece.value_bits + 7U) / 8U, aggregate_alignment(signature->parameters[i].type));
        } else {
            const auto view = hard_register(*facts_.unit(piece.location.reg), piece.value_bits);
            if (facts_.floating(view.id)) store(view, cell, (piece.value_bits + 7U) / 8U);
            else store_piece(view, cell, piece.value_bits, 16);
        }
    }
    if (memory_result && !tail) {
        const auto& result = layout.results.front();
        if (result.indirect && aggregates_.contains(item.id.value)) return;
        memory_value(item.id, result.indirect ? Address::in_slot(*result_slot)
            : Address::in_slot(*argument_area, static_cast<std::int64_t>(result.pieces.front().location.stack_offset)), true);
        return;
    }
    // The only copy-out of a cell takes its register, which other
    // copy-outs read through a register of their own.
    for (const auto& [index, view] : cells) {
        const std::pair key{item.id.value, index};
        if (const auto found = cell_definitions_.find(key); found != cell_definitions_.end()) {
            move(reg(found->second), view);
        } else if (shared_cells_.contains(key)) {
            const auto output = new_register(view.mode.bits);
            move(output, view);
            cell_outputs_.insert_or_assign(key, output);
        }
    }
    if (results.empty()) {
        if (vector_result && result_slot) vector_memory(item.id, Address::in_slot(*result_slot), true, vector_slot_alignment());
        return;
    }
    if (vector_result && !result_slot) {
        if (vector_word_pieces(item.id, layout.results.front())) {
            std::vector<std::pair<Register, const ValuePiece*>> words;
            for (const auto& [physical, piece] : results) {
                auto word = new_register(word_bits_);
                move(word, hard_register(physical.id, word_bits_));
                words.emplace_back(word, piece);
            }
            compose_vector(vector_parts_.at(item.id.value).front(), words);
            return;
        }
        for (const auto& [physical, piece] : results)
            move_vector_result(vector_parts_.at(item.id.value)[piece->value_bit_offset / facts_.vector_bits],
                               physical, item.type, *piece, false);
        return;
    }
    if (result_slot) {
        const auto slot = *result_slot;
        const auto base = in_place ? Address::at(result_addresses_.front().first) : Address::in_slot(slot);
        const auto alignment = in_place ? aggregate_alignment(item.type)
                                        : result_.function.stack_slots[slot.value].alignment;
        for (const auto& [physical, piece] : results) {
            const auto offset = piece->value_bit_offset / 8U;
            const auto aligned = std::min(alignment, offset_alignment(offset));
            const auto to = advanced(base, offset, (piece->value_bits + 7U) / 8U);
            if (floating_piece(*piece, aligned)) {
                const auto part = new_floating(piece->value_bits);
                copy(part, hard_register(physical.id, piece->value_bits));
                store(part, to, piece->value_bits / 8U, aligned);
                continue;
            }
            const auto part = new_register(word_bits_);
            move(part, hard_register(physical.id, word_bits_));
            store_piece(part, to, piece->value_bits, aligned, false, piece->carrier_bits);
        }
        if (vector_result) vector_memory(item.id, Address::in_slot(slot), true, vector_slot_alignment());
        return;
    }
    const auto targets = chunks(item.id);
    if (targets.size() == 1 && results.size() == 1 &&
        results.front().second->value_bit_offset == 0) {
        move(targets.front(), results.front().first);
        return;
    }
    std::vector<std::pair<Register, const ValuePiece*>> parts;
    for (const auto& [physical, piece] : results) {
        const auto part = new_register(word_bits_);
        move(part, hard_register(physical.id, word_bits_));
        parts.emplace_back(part, piece);
    }
    compose(targets, parts);
}

std::vector<const ValuePiece*> FunctionSelector::argument_pieces(const ArgumentAssignment& assignment) {
    std::vector<const ValuePiece*> pieces;
    for (const auto& piece : assignment.pieces) pieces.push_back(&piece);
    for (const auto& piece : assignment.shadows) pieces.push_back(&piece);
    return pieces;
}

bool FunctionSelector::aggregate_argument(const mir::ManagedValue& call, const mir::CallArgument& argument, Address source,
                                          const ArgumentAssignment& assignment,
                                          std::optional<machine::StackSlotId> argument_area,
                                          const std::unordered_map<const ValuePiece*, Register>& buffers,
                                          std::vector<Placement>& placements) {
    const auto size = aggregate_bytes(argument.type);
    const auto alignment = !argument.in_memory ? 16U
        : argument.memory_alignment ? argument.memory_alignment : aggregate_alignment(argument.type);
    if (!call.must_tail && whole_indirect(assignment, size * 8U) &&
        (argument.prepared || assignment.pieces.front().callee_copies) && alignment >= aggregate_alignment(argument.type)) {
        const auto pointer = address_register(source);
        for (const auto* piece : argument_pieces(assignment)) placements.push_back({pointer, piece});
        return true;
    }
    std::optional<machine::StackSlotId> copy_slot;
    if (assignment.indirect && !call.must_tail) {
        // Passing a fresh snapshot by address gives the callee its
        // private copy. It must be rebuilt on every execution of the
        // call and have no other readers. MIR counts the operand and
        // its logical call argument separately.
        const auto id = *argument.value;
        if (fold_homes_ && !argument.in_memory && buffers.empty() &&
            whole_indirect(assignment, size * 8U) && source.kind == Address::Kind::Slot &&
            source.slot.value >= source_->slots.size() && !source.offset &&
            aggregates_.contains(id.value) && uses_[id.value] == 2 &&
            std::ranges::count(call.operands, id) == 1 && block_of(id) == block_of(call.id) &&
            value(id).kind != mir::ValueKind::Parameter && value(id).kind != mir::ValueKind::Phi) {
            copy_slot = source.slot;
        } else {
            copy_slot = temporary_slot(size, std::max(facts_.stack_alignment, aggregate_alignment(argument.type)),
                                       "$argument.copy", call.location);
            copy_bytes(Address::in_slot(*copy_slot), source, size, alignment);
        }
    }
    for (const auto* part : argument_pieces(assignment)) {
        const auto& piece = *part;
        if (piece.value_bit_offset % 8U != 0) {
            unsupported(call.location, "record pieces that do not start at a byte");
            return false;
        }
        const auto offset = piece.value_bit_offset / 8U;
        if (const auto found = buffers.find(part); found != buffers.end()) {
            copy_bytes(Address::at(found->second), advanced(source, offset, 8),
                       (piece.indirect_value_bits + 7U) / 8U,
                       std::min({alignment, aggregate_alignment(argument.type), offset_alignment(offset)}));
            placements.push_back({found->second, part});
            continue;
        }
        if (copy_slot) {
            placements.push_back({slot_address(*copy_slot, static_cast<std::int32_t>(offset)),
                                  &piece});
            continue;
        }
        if (piece.location.kind == LocationKind::Stack) {
            if (argument.prepared) continue;
            copy_bytes(Address::in_slot(*argument_area,
                                        static_cast<std::int64_t>(piece.location.stack_offset)),
                       advanced(source, offset, 8), (piece.value_bits + 7U) / 8U,
                       std::min({alignment, offset_alignment(offset),
                                 offset_alignment(piece.location.stack_offset)}));
            continue;
        }
        auto carrier = load_transported(advanced(source, offset, 8), piece,
                                        std::min(alignment, offset_alignment(offset)));
        if (!call.must_tail) carrier = extend_record_piece(carrier, piece);
        placements.push_back({carrier, &piece});
    }
    return true;
}

bool FunctionSelector::tail_record_buffers(const mir::ManagedValue& call, const CallLayout& layout, const ParameterOutputs& outputs,
                                           std::unordered_map<const ValuePiece*, Register>& buffers) {
    TailCopyStorage storage(layout_->call, layout);
    std::vector<const ValuePiece*> incoming;
    for (const auto& arg : layout_->call.arguments) {
        if (!arg.indirect || arg.value.transport != ValueTransport::Direct ||
            (arg.argument_index < parameter_outputs_.size() && parameter_outputs_[arg.argument_index])) continue;
        for (const auto& piece : arg.pieces) {
            if (piece.callee_copies) continue;
            const auto alignment = std::max(1U, piece.value_bit_offset == 0 ? arg.value.alignment_bits / 8U :
                std::min<unsigned>(arg.value.alignment_bits / 8, offset_alignment(piece.value_bit_offset / 8)));
            storage.buffers.push_back({(piece.indirect_value_bits + 7U) / 8U, alignment});
            incoming.push_back(&piece);
        }
    }
    for (const auto& out : parameter_outputs_) {
        if (out && !out->indirect_value_bits && out->location.kind == LocationKind::Stack)
            storage.reserve_through(out->location.stack_offset + (out->value_bits + 7U) / 8U);
    }
    for (const auto& arg : layout.arguments) {
        if (!arg.indirect) continue;
        for (const auto& piece : arg.pieces) {
            if (arg.argument_index < outputs.size() && outputs[arg.argument_index] &&
                same_channel(piece, *outputs[arg.argument_index])) continue;
            const auto bytes = (piece.indirect_value_bits + 7U) / 8U;
            const auto alignment = std::max(1U, piece.value_bit_offset == 0 ? arg.value.alignment_bits / 8U :
                std::min<unsigned>(arg.value.alignment_bits / 8, offset_alignment(piece.value_bit_offset / 8)));
            const auto found = storage.take(bytes, alignment);
            if (!found) {
                unsupported(call.location, "[[musttail]] by-address arguments without surviving copy storage");
                return false;
            }
            if (found->buffer) {
                const auto address = incoming_piece(*incoming[*found->buffer], word_bits_, call.location);
                if (!address) return false;
                buffers.emplace(&piece, *address);
            } else {
                buffers.emplace(&piece, slot_address(incoming_slot(static_cast<std::uint32_t>(found->stack_offset),
                                                                  bytes, call.location), 0));
            }
        }
    }
    return true;
}

void FunctionSelector::append_clobbers(Instruction& call, const std::vector<std::string>& names) {
    for (const auto& name : names) {
        const auto physical = facts_.unit(name);
        if (!physical || *physical == facts_.stack_pointer) continue;
        const auto bits = facts_.floating(*physical) ? facts_.vector_bits : word_bits_;
        const auto* view = find_register(target_, name);
        const auto reg = hard_register(*physical, view && facts_.floating(*physical) ?
                                       std::min<unsigned>(bits, view->bits) : bits);
        if (std::none_of(call.clobbers.begin(), call.clobbers.end(),
                         [&](const Register& present) { return present.id == reg.id; })) {
            call.clobbers.push_back(reg);
        }
    }
}

Register FunctionSelector::promote(Register from, const ValuePiece& piece) {
    if (piece.promotion == AbiExtensionKind::None || floating_register(from)) return from;
    return extend(from, piece.value_bits, piece.promotion == AbiExtensionKind::Sign,
                  piece.carrier_bits);
}

Register FunctionSelector::extend_for_piece(Register from, const ValuePiece& piece) {
    from = promote(from, piece);
    if (piece.extension == AbiExtensionKind::None || piece.carrier_bits >= word_bits_ ||
        floating_register(from)) {
        return from;
    }
    return extend(from, piece.carrier_bits, piece.extension == AbiExtensionKind::Sign, word_bits_);
}

Register FunctionSelector::extend_record_piece(Register from, const ValuePiece& piece) {
    if (floating_register(from)) return from;
    const auto fill = [&](AbiExtensionKind kind, unsigned bits, unsigned width) {
        if (kind == AbiExtensionKind::None || bits >= width) return;
        if (bits == 8 || bits == 16 || bits == 32)
            from = extend(from, bits, kind == AbiExtensionKind::Sign, width);
        else
            from = extend_field(from, bits, kind == AbiExtensionKind::Sign, width);
    };
    fill(piece.promotion, piece.value_bits, piece.carrier_bits);
    fill(piece.extension, piece.carrier_bits, word_bits_);
    return from;
}

CallPreservation FunctionSelector::call_preservation(const hir::FunctionSignature& signature,
                                                     const AbiEntry& abi) {
    const auto [cached, inserted] = call_preservations_.try_emplace(abi.id.value);
    if (inserted) {
        cached->second = preserved_by_calls(register_file(abi), subtarget_, options_, abi, facts_);
    }
    auto kept = cached->second;
    for (const auto& name : signature.clobbers) {
        if (auto unit = facts_.unit(name)) kept.preserved_bits[*unit] = 0;
    }
    return kept;
}

bool FunctionSelector::same_register(std::string_view a, std::string_view b) const {
    return facts_.unit(a) == facts_.unit(b);
}

bool FunctionSelector::same_channel(const ValuePiece& a, const ValuePiece& b) const {
    return same_tail_piece(a, b, [&](auto left, auto right) { return same_register(left, right); });
}

std::string_view FunctionSelector::tail_layout_failure(const hir::FunctionSignature& signature, const AbiEntry& abi,
                                                       const SignatureLayout& layout, bool sibling) const {
    const auto popped = hir::manual_interface(signature) && signature.stack_cleanup == "callee"
        ? layout.call.outgoing_area_size : 0;
    if (const auto failure = tail_stack_failure(*abi_, layout_->call, popped_bytes_, abi, layout.call, popped);
        !failure.empty()) return failure;
    const auto returned = hir_.function(source_->source).result_type;
    // A caller without a result drops one in registers.
    if (is_void(hir_, returned) && std::ranges::none_of(layout.results, [](const auto& result) {
            return result.indirect || result.stack_size != 0;
        })) return {};
    if (returned != signature.result_type ||
        !compatible_tail_results(layout_->results, layout.results,
            [&](std::string_view a, std::string_view b) { return same_register(a, b); },
            [&](const ValuePiece& a, const ValuePiece& b) { return same_channel(a, b); }, sibling))
        return "caller and callee result locations are incompatible";
    return {};
}

const mir::ManagedValue* FunctionSelector::single_store(mir::SlotId slot, std::optional<mir::ValueId> call) const {
    const mir::ManagedValue* stored = nullptr;
    for (const auto& user : source_->values) {
        if (user.id != call && std::ranges::any_of(user.call_arguments, [&](const auto& arg) { return arg.cell == slot; }))
            return nullptr;
        if (user.slot != slot) continue;
        if (user.kind == mir::ValueKind::SlotAddress) return nullptr;
        if (user.kind == mir::ValueKind::Store) {
            if (stored) return nullptr;
            stored = &value(user.operands.front());
        }
    }
    return stored;
}

bool FunctionSelector::forwarded_input(mir::ValueId id, const ValuePiece& destination) const {
    const auto* input = &value(id);
    while (input->kind == mir::ValueKind::Cast && input->cast == mir::CastOperation::Reinterpret &&
           bits_of(input->id) == bits_of(input->operands.front())) input = &value(input->operands.front());
    if (input->kind == mir::ValueKind::Load && input->slot && !input->is_volatile_access) {
        const auto* stored = single_store(*input->slot);
        if (!stored) return false;
        input = stored;
    }
    if (input->kind != mir::ValueKind::Parameter || input->parameter_address || input->parameter_byte_offset)
        return false;
    const auto& source = layout_->call.arguments[input->parameter_index];
    return !source.indirect && std::ranges::any_of(source.pieces,
        [&](const ValuePiece& piece) { return same_channel(piece, destination); });
}

bool FunctionSelector::can_sibling_call(const mir::ManagedValue& item, const hir::FunctionSignature& signature,
                                        const AbiEntry& abi, const SignatureLayout& layout,
                                        const CallPreservation& kept) {
    const auto& caller = hir_.function(source_->source);
    const auto* callee = item.callee ? &hir_.function(*item.callee) : nullptr;
    const auto in_only = [](const hir::Parameter& parameter) {
        return parameter.mode == ParameterMode::In;
    };
    const auto special = [](const hir::Function& entity) {
        const auto has_attribute = [&](const FunctionDecl* decl) {
            return decl && (decl->attribute("returns_twice") || decl->attribute("interrupt"));
        };
        return has_attribute(entity.definition) ||
               std::ranges::any_of(entity.declarations, has_attribute);
    };
    if (caller.naked || !caller.variadic_bindings.empty() || signature.variadic ||
        special(caller) || (callee && special(*callee)) ||
        !std::ranges::all_of(caller.parameters, in_only) ||
        !std::ranges::all_of(signature.parameters, in_only)) {
        return false;
    }
    // The two ABIs must agree on the return address and the callee's
    // argument area must fit at the caller's entry SP.
    if (!tail_layout_failure(signature, abi, layout, true).empty()) return false;
    const auto clobbered = [&](std::string_view reg) {
        const auto unit = facts_.unit(reg);
        return unit && *unit != facts_.link_register && std::ranges::any_of(abi_->call_clobbers, [&](const std::string& name) {
            return facts_.unit(name) == unit;
        });
    };
    for (const auto& result : layout.results) {
        if (!result.indirect) continue;
        if (!item.slot || !source_->slots[item.slot->value].result ||
            !clobbered(result.pieces.front().location.reg) ||
            (!result.indirect_result_reg.empty() && !clobbered(result.indirect_result_reg))) return false;
    }
    for (const auto& assignment : layout.call.arguments) {
        if (assignment.indirect) return false;
        for (const auto* piece : argument_pieces(assignment)) {
            if (piece->location.kind == LocationKind::Register &&
                !clobbered(piece->location.reg)) return false;
        }
    }
    for (const auto& hidden : layout.call.implicit_register_values) {
        if (!clobbered(hidden.reg)) return false;
    }

    if (!sibling_access_) {
        // Without callee summaries every address argument counts as
        // captured by the call itself, even for a read-only callee.
        sibling_access_.emplace(*source_, hir_, target_);
        sibling_frame_safe_ = std::ranges::none_of(source_->values, [](const mir::ManagedValue& value) {
            return value.kind == mir::ValueKind::DynamicAlloca || value.parameter_stack_address;
        });
        sibling_preserved_ = preserved_by_function(register_file(*abi_), subtarget_, options_, hir_, caller, facts_);
    }
    return sibling_frame_safe_ &&
        std::ranges::none_of(source_->slots, [&](const mir::ManagedSlot& slot) {
            // The result object belongs to our caller and survives the jump.
            return slot.physical_location || (!slot.result && sibling_access_->captured(slot.id, item.id));
        }) &&
        std::ranges::equal(sibling_preserved_.preserved_bits, kept.preserved_bits,
            [](auto required, auto preserved) { return required <= preserved; });
}

// --- Returns and other terminators ---

void FunctionSelector::lower_terminator(const mir::ManagedTerminator& terminator) {
    Instruction result;
    switch (terminator.kind) {
    case mir::TerminatorKind::Return:
        result.kind = machine::InstructionKind::Return;
        if (terminator.value && !tail_call_ && value(*terminator.value).kind == mir::ValueKind::RecordPieces) {
            const auto& operands = value(*terminator.value).operands;
            const auto& pieces = layout_->results.front().pieces;
            if (whole_indirect(layout_->results.front(), bits_of(*terminator.value))) {
                if (result_addresses_.empty()) return;
                unsigned offset = 0;
                for (auto part : operands) {
                    memory_value(part, Address::at(result_addresses_.front().first, offset), false);
                    offset += bits_of(part) / 8;
                }
                return_result_address(result);
            } else for (std::size_t i = 0; i < pieces.size(); ++i) {
                if (!held(operands[i])) return;
                const auto physical = transport_register(pieces[i].location.reg, terminator.location);
                if (!physical) return;
                const auto source = extend_record_piece(reg(operands[i]), pieces[i]);
                const auto destination = hard_register(*physical, source.mode.bits);
                move(destination, source);
                result.uses.push_back(destination);
            }
        } else if (terminator.value && !tail_call_ && !terminator.in_memory &&
                   !aggregates_.contains(terminator.value->value) &&
                   layout_->results.size() == 1 && whole_indirect(layout_->results.front(), bits_of(*terminator.value))) {
            if (result_addresses_.empty()) return;
            memory_value(*terminator.value, Address::at(result_addresses_.front().first), false);
            return_result_address(result);
        } else if (terminator.value && !tail_call_ && manual_register(hir_.function(source_->source).result_location) &&
            !layout_->results.empty() && (layout_->results.front().indirect ||
                layout_->results.front().pieces.front().location.kind == LocationKind::Stack)) {
            const auto& assignment = layout_->results.front();
            memory_value(*terminator.value, assignment.indirect ? Address::at(result_addresses_.front().first)
                : incoming_endpoint(assignment.pieces.front()), false);
        } else if (terminator.value && !tail_call_ &&
            (terminator.in_memory || aggregates_.contains(terminator.value->value))) {
            const auto source = terminator.in_memory ? record_source(*terminator.value)
                : Address::in_slot(aggregates_.at(terminator.value->value));
            if (!return_aggregate(terminator, result, source)) return;
        } else if (terminator.value && !tail_call_ && vector_parts_.contains(terminator.value->value)) {
            const auto id = *terminator.value;
            if (layout_->results.size() == 1 && vector_word_pieces(id, layout_->results.front())) {
                const auto words = split_vector_words(vector_parts_.at(id.value).front());
                for (const auto& piece : layout_->results.front().pieces) {
                    const auto physical = hard_register(*facts_.unit(piece.location.reg), word_bits_);
                    move(physical, words[piece.value_bit_offset / word_bits_]);
                    result.uses.push_back(physical);
                }
            } else if (layout_->results.size() == 1 && vector_register_pieces(id, layout_->results.front())) {
                for (const auto& piece : layout_->results.front().pieces) {
                    const auto part = vector_parts_.at(id.value)[piece.value_bit_offset / facts_.vector_bits];
                    const auto physical = hard_register(*facts_.unit(piece.location.reg), part.mode.bits);
                    move_vector_result(physical, part, value(id).type, piece, true);
                    result.uses.push_back(physical);
                }
            } else if (!return_aggregate(terminator, result, Address::in_slot(vector_slot(id, true)))) return;
        } else if (terminator.value && !tail_call_) {
            if (!held(*terminator.value)) return;
            if (layout_->results.size() != 1 || layout_->results.front().indirect) {
                unsupported(terminator.location, "results that the ABI returns in memory");
                return;
            }
            auto parts = chunks(*terminator.value);
            if (layout_->results.front().pieces.size() != 1 && parts.size() == 1 &&
                !is_vector(hir_, value(*terminator.value).type)) parts = split_bits(parts.front());
            std::vector<std::pair<Register, std::uint32_t>> placed;
            for (const auto& piece : layout_->results.front().pieces) {
                if (piece.location.kind != LocationKind::Register) {
                    unsupported(terminator.location, "results that the ABI returns in memory");
                    return;
                }
                const auto physical = transport_register(piece.location.reg, terminator.location);
                if (!physical) return;
                const auto source = piece_of(parts, piece);
                if (!source) {
                    unsupported(terminator.location, "ABI pieces that straddle words");
                    return;
                }
                placed.emplace_back(extend_for_piece(*source, piece), *physical);
            }
            // Nothing reads an undefined result. A return that names its
            // registers would keep them live from the entry.
            if (value(*terminator.value).kind == mir::ValueKind::Undefined) placed.clear();
            for (const auto& [source, physical] : placed) {
                const auto destination = hard_register(physical, source.mode.bits);
                move(destination, source);
                result.uses.push_back(destination);
            }
        }
        if (!tail_call_ && !return_cells(terminator, result)) return;
        if (!tail_call_ && popped_bytes_) result.operands.push_back(immediate_operand(popped_bytes_));
        break;
    case mir::TerminatorKind::Branch:
        result.kind = machine::InstructionKind::Branch;
        result.operands.push_back(block_operand(terminator.successors.front().value));
        break;
    case mir::TerminatorKind::ConditionalBranch: {
        result.kind = machine::InstructionKind::ConditionalBranch;
        branch_on(*terminator.value, result);
        for (const auto successor : terminator.successors) {
            result.operands.push_back(block_operand(successor.value));
        }
        break;
    }
    case mir::TerminatorKind::IndirectBranch: {
        result.kind = machine::InstructionKind::IndirectBranch;
        // A naked body's musttail jumps to the callee's entry, which reads
        // its arguments where the jump leaves them.
        if (const auto* callee = naked_jump(terminator)) {
            result.operands.emplace_back(
                machine::SymbolOperand{callee->link_symbol, 0, true, std::nullopt, callee->id});
            if (terminator.naked_must_tail) {
                naked_tail_inputs(*callee, terminator.location, result);
            } else {
                for (const auto& parameter : callee->parameters)
                    if (const auto location = manual_register(parameter.physical_location))
                        if (const auto unit = facts_.unit(*location))
                            result.uses.push_back(hard_register(*unit, type_bits(hir_, parameter.type)));
            }
            break;
        }
        const auto destination = reg(*terminator.value);
        result.operands.push_back(register_operand(destination));
        result.uses.push_back(destination);
        for (const auto successor : terminator.successors) {
            result.operands.push_back(block_operand(successor.value));
        }
        break;
    }
    case mir::TerminatorKind::Unreachable:
        result.kind = machine::InstructionKind::Unreachable;
        result.has_side_effects = true;
        break;
    case mir::TerminatorKind::Trap:
        result.kind = machine::InstructionKind::Trap;
        result.has_side_effects = true;
        break;
    case mir::TerminatorKind::None:
        diagnostics_.error(terminator.location,
                           "managed MIR block has no terminator during " + std::string(facts_.name) + " selection");
        result.kind = machine::InstructionKind::Unreachable;
        break;
    }
    emit(std::move(result));
}

void FunctionSelector::return_result_address(Instruction& result) {
    const auto& name = layout_->results.front().indirect_result_reg;
    if (name.empty() || result_addresses_.empty()) return;
    if (const auto physical = facts_.unit(name)) {
        const auto destination = hard_register(*physical, word_bits_);
        copy(destination, result_addresses_.front().first);
        result.uses.push_back(destination);
    }
}

bool FunctionSelector::return_aggregate(const mir::ManagedTerminator& terminator, Instruction& result, Address source) {
    if (layout_->results.size() != 1) return false;
    const auto& assignment = layout_->results.front();
    const auto type = terminator.in_memory ? source_->result_type : value(*terminator.value).type;
    const auto alignment = !terminator.in_memory ? 16U
        : terminator.memory_alignment ? terminator.memory_alignment : aggregate_alignment(type);
    if (assignment.indirect) {
        const auto& returned = value(*terminator.value);
        if (terminator.in_memory && returned.kind == mir::ValueKind::SlotAddress &&
            source_->slots[returned.slot->value].result) {
            return_result_address(result);
            return true;
        }
        for (const auto& [address, piece] : result_addresses_) {
            const auto offset = piece->value_bit_offset / 8U;
            copy_bytes(Address::at(address), advanced(source, offset, 8),
                       (piece->indirect_value_bits + 7U) / 8U,
                       std::min({alignment, aggregate_alignment(type), offset_alignment(offset)}));
        }
        return_result_address(result);
        return true;
    }
    std::vector<std::pair<Register, std::uint32_t>> placed;
    for (const auto& piece : assignment.pieces) {
        if (piece.location.kind != LocationKind::Register) {
            unsupported(terminator.location, "results that the ABI returns in memory");
            return false;
        }
        const auto physical = transport_register(piece.location.reg, terminator.location);
        if (!physical) return false;
        const auto offset = piece.value_bit_offset / 8U;
        placed.emplace_back(
            load_transported(advanced(source, offset, 8), piece,
                             std::min(offset_alignment(offset), alignment)),
            *physical);
    }
    for (const auto& [part, physical] : placed) {
        const auto destination = hard_register(physical, part.mode.bits);
        move(destination, part);
        result.uses.push_back(destination);
    }
    return true;
}

bool FunctionSelector::return_cells(const mir::ManagedTerminator& terminator, Instruction& result) {
    const auto& entity = hir_.function(source_->source);
    if (hir::manual_interface(entity)) {
        for (const auto& slot : source_->slots) {
            if (!slot.live_on_return || !slot.source_parameter) continue;
            const auto& output = parameter_outputs_[*slot.source_parameter];
            if (!output) continue;
            deliver_cell(slot, *output, result.uses);
        }
    }
    if (!returns_cells(entity)) return true;
    for (std::size_t index = 0; index < entity.parameters.size(); ++index) {
        const auto name = planned_output(entity, index);
        if (!name) continue;
        std::optional<Register> source;
        if (const auto found = block_cells_.find(static_cast<std::uint32_t>(index));
            found != block_cells_.end()) {
            if (!held(found->second)) return false;
            source = reg(found->second);
        } else if (const auto initial = cell_initials_.find(static_cast<std::uint32_t>(index));
                   initial != cell_initials_.end()) {
            source = initial->second;
        }
        if (!source) continue;
        const auto physical = transport_register(std::string{*name}, terminator.location);
        if (!physical) return false;
        const auto destination = hard_register(*physical, source->mode.bits);
        move(destination, *source);
        result.uses.push_back(destination);
    }
    return true;
}

void FunctionSelector::deliver_cell(const mir::ManagedSlot& slot, const ValuePiece& output, std::vector<Register>& uses) {
    const auto source = Address::in_slot({slot.id.value});
    if (output.indirect_value_bits || output.location.kind == LocationKind::Stack) {
        copy_bytes(incoming_endpoint(output), source, aggregate_bytes(slot.type), aggregate_alignment(slot.type));
    } else {
        const auto from = load_transported(source, output, 16);
        const auto to = hard_register(*facts_.unit(output.location.reg), from.mode.bits);
        move(to, from);
        uses.push_back(to);
    }
}

} // namespace cross::native
