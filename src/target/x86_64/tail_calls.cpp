// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/tail_calls.hpp"
#include "backend/native/debug_info.hpp"
#include "middle/mir_permutation.hpp"
#include "target/abi_lowering.hpp"
#include "target/tail_transport.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/registers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

void check_naked_transfers(const mir::ManagedFunction& body, const hir::Module& module,
                           const Subtarget& processor, Diagnostics& diagnostics) {
    if (std::ranges::none_of(body.blocks, [](const auto& block) { return block.terminator.naked_must_tail; }))
        return;
    const auto& caller = module.function(body.source);
    const auto& target = processor.target();
    const auto* own = find_abi(target, caller.abi);
    const auto incoming = naked_interface(module, processor, caller, &diagnostics);
    for (const auto& block : body.blocks) {
        const auto& term = block.terminator;
        if (!term.naked_must_tail || !term.value) continue;
        const auto& address = body.values[term.value->value];
        if (!address.callee) continue;
        const auto& callee = module.function(*address.callee);
        const auto* theirs = find_abi(target, callee.abi);
        const auto outgoing = naked_interface(module, processor, callee, &diagnostics);
        if (!own || !theirs) continue;
        if (const auto hidden = naked_tail_hidden_input(outgoing.stack); !hidden.empty()) {
            diagnostics.error(term.location, "musttail in a naked function cannot supply the implicit ABI "
                                             "value in '" + std::string(hidden) + "'");
            continue;
        }
        const auto failure = tail_stack_failure(*own, incoming.stack, incoming.popped,
                                                *theirs, outgoing.stack, outgoing.popped);
        if (!failure.empty())
            diagnostics.error(term.location, "musttail in a naked function cannot reach '" +
                              callee.source_name + "': " + std::string(failure));
    }
}


namespace {

std::string_view tail_preservation_failure(
    const hir::Module&, const DynamicAbiPlans&, const machine::Function&, const machine::Instruction&);

} // namespace

bool returns_twice_or_interrupt(const hir::Function& entity) {
    const auto special = [](const cross::FunctionDecl* declaration) {
        return declaration && (declaration->attribute("returns_twice") ||
                               declaration->attribute("interrupt"));
    };
    return special(entity.definition) ||
           std::any_of(entity.declarations.begin(), entity.declarations.end(),
                       special);
}

bool MachineLowerer::same_tail_register(std::string_view a, std::string_view b) {
    const auto* left = find_register_view(a);
    const auto* right = find_register_view(b);
    return left && right && left->storage_id == right->storage_id &&
           left->bit_offset == right->bit_offset;
}

CallLayout MachineLowerer::tail_manual_stack(const ManualAbiPlan& plan) {
    CallLayout layout;
    layout.used_stack_size = plan.stack.extent + plan.stack.home_space_size;
    layout.outgoing_area_size = plan.stack.outgoing_area_size;
    layout.outgoing_area_alignment = plan.stack.outgoing_area_alignment;
    return layout;
}

void MachineLowerer::reserve_tail_outputs(const ManualAbiPlan& plan, TailCopyStorage& storage) const {
    for (const auto& parameter : plan.parameters)
        if (parameter.mode != ParameterMode::In && parameter.output.kind == ManualBoundaryKind::Stack)
            storage.reserve_through(manual_caller_offset(plan, parameter.output) +
                                    value_size(hir_, parameter.type));
}

std::vector<ReturnAssignment> MachineLowerer::tail_manual_results(const ManualAbiPlan& plan) const {
    if (!plan.result.present) return {};
    ReturnAssignment result;
    const auto& boundary = plan.result.output;
    const auto bits = type_bits(hir_, plan.result.type);
    result.indirect = boundary.is_indirect();
    result.indirect_result_reg = plan.result.indirect_result_register;
    if (boundary.is_indirect() || boundary.is_stack()) {
        auto& piece = result.pieces.emplace_back();
        piece.location = boundary.is_stack()
            ? Location{LocationKind::Stack, {}, manual_caller_offset(plan, boundary)}
            : Location{LocationKind::Register, std::string(boundary.register_view->name)};
        piece.value_bits = piece.carrier_bits = result.indirect ? 64 : bits;
        piece.indirect_value_bits = result.indirect ? bits : 0;
    } else {
        result.pieces = manual_pieces(boundary, bits);
    }
    return {std::move(result)};
}

std::string_view MachineLowerer::tail_boundary_failure(const machine::Instruction& call,
    const CallLayout& outgoing, const std::vector<ReturnAssignment>& results,
    const AbiEntry& abi, std::size_t callee_pop) const {
    const auto& caller = hir_.function(current_.source);
    const auto* manual = manual_plans_.find(current_.source);
    const auto* caller_abi = abi_model(caller.abi);
    const auto* incoming = entry_arguments();
    if (!caller_abi || (!manual && !incoming)) return "the caller ABI could not be classified";
    if (!caller.variadic_bindings.empty()) return "the caller's variadic state addresses its frame";
    if (const auto failure = tail_stack_failure(*caller_abi, manual ? tail_manual_stack(*manual) : *incoming,
            manual && manual->callee_cleanup ? manual->stack.outgoing_area_size : 0,
            abi, outgoing, callee_pop); !failure.empty()) return failure;
    auto own = manual ? tail_manual_results(*manual) : std::vector<ReturnAssignment>{};
    if (!manual) {
        if (auto result = own_result()) own.push_back(std::move(*result));
    }
    if (!compatible_tail_results(own, results, same_tail_register,
            [](const auto& a, const auto& b) { return same_tail_piece(a, b, same_tail_register); }))
        return "caller and callee result locations are incompatible";
    if (call.noreturn_call) return {};
    const auto* manual_callee = manual_plans_.find(call.direct_callee, call.call_signature);
    if (!manual && !manual_callee)
        return tail_preservation_failure(hir_, dynamic_plans_, current_, call);
    const auto contract = [&](std::optional<hir::FunctionId> direct, std::optional<hir::TypeId> indirect,
                              const ManualAbiPlan* plan) {
        auto ranges = dynamic_plans_.preserved_ranges(hir_, direct, indirect);
        if (!plan) return ranges;
        const auto output = [&](const ManualBoundary& endpoint) {
            if (endpoint.kind == ManualBoundaryKind::DirectRegister)
                ranges[endpoint.register_view->storage_id] = {};
            for (const auto& piece : endpoint.register_pieces)
                ranges[piece.register_view->storage_id] = {};
        };
        for (const auto& p : plan->parameters) if (p.mode != ParameterMode::In) output(p.output);
        output(plan->result.output);
        if (const auto* view = find_register_view(plan->result.indirect_result_register))
            ranges[view->storage_id] = {};
        return ranges;
    };
    const auto required = contract(current_.source, std::nullopt, manual);
    const auto kept = contract(call.direct_callee, call.call_signature, manual_callee);
    for (unsigned i = 0; i < required.size(); ++i)
        if (!kept[i].contains(required[i])) return "the callee clobber contract exceeds the caller contract";
    return {};
}

bool MachineLowerer::extended_automatic_tail(const machine::Instruction& call, const SignatureLayout& layout) const {
    if (!call.must_tail) return false;
    const auto signature = hir::call_signature(hir_, call.direct_callee, call.call_signature);
    const auto extended_type = [&](hir::TypeId type) {
        return !is_void(hir_, type) && (!scalar_boundary_type(type) || is_floating(hir_, type));
    };
    return dynamic_stack_ || hard_register_boundaries_ || options_.code_model == CodeModel::Large ||
        manual_plans_.find(current_.source) || !call.direct_callee || signature->variadic ||
        extended_type(signature->result_type) ||
        std::ranges::any_of(layout.results, [](const auto& result) {
            return result.indirect || result.stack_size || result.pieces.size() != 1;
        }) ||
        std::ranges::any_of(call.call_argument_types, extended_type) ||
        std::ranges::any_of(layout.call.arguments, [&](const auto& argument) {
            if (argument.indirect || argument.pieces.size() != 1) return true;
            const auto& piece = argument.pieces.front();
            if (piece.location.kind != LocationKind::Register) return false;
            const auto* view = find_register_view(piece.location.reg);
            return view && !current_function_may_clobber(*view);
        });
}

bool MachineLowerer::select_automatic_tail(const mir::ManagedValue& value, machine::Instruction& call,
                           const std::optional<SignatureLayout>& layout,
                           std::vector<machine::Instruction>& code) {
    const auto signature = hir::call_signature(hir_, call.direct_callee, call.call_signature);
    const auto& abi = *abi_model(signature->abi);
    const auto reject = [&](std::string_view condition) {
        diagnostics_.error(call.location, "x86-64 cannot satisfy musttail: " + std::string(condition));
        return false;
    };
    if (const auto failure = tail_boundary_failure(call, layout->call, layout->results, abi, 0);
        !failure.empty()) return reject(failure);
    const auto* in = entry_arguments();
    const auto* manual = manual_plans_.find(current_.source);
    std::vector<machine::Register> delivered;
    if (manual) {
        for (std::size_t i = 0; i < signature->parameters.size(); ++i) {
            if (signature->parameters[i].mode == ParameterMode::In) continue;
            const auto slot = *value.call_arguments[i].cell;
            const auto& parameter = manual->parameters[*source_->slots[slot.value].source_parameter];
            const auto pointer = tail_output_pointer(parameter, call, code);
            if (!pointer) return reject("caller and callee parameter output channels are incompatible");
            if (signature->parameters[i].mode == ParameterMode::InOut)
                code.push_back(boundary_memory_copy(call, frame_address({slot.value}), *pointer,
                                                    type_bits(hir_, parameter.type)));
            call.operands[i + 1] = pointer->base;
        }
        if (const auto failure = deliver_manual_tail_outputs(*manual, value, call, layout->call, code, delivered, nullptr, &*layout);
            !failure.empty()) return reject(failure);
    }
    TailArguments tail;
    if (!layout->results.empty() && layout->results.front().indirect) {
        if (manual) tail.result_pointers.push_back(manual_home("$manualresultptr"));
        else for (const auto home : selected_result_homes_) tail.result_pointers.push_back(frame_address(home));
    }
    TailCopyStorage storage(manual ? tail_manual_stack(*manual) : *in, layout->call);
    if (manual) reserve_tail_outputs(*manual, storage);
    std::vector<BoundaryAddress> incoming_buffers;
    if (manual) {
        for (const auto& parameter : manual->parameters) {
            if (!parameter.input.is_indirect() || parameter.mode != ParameterMode::In) continue;
            storage.buffers.push_back({value_size(hir_, parameter.type), storage_alignment(hir_, parameter.type)});
            incoming_buffers.push_back(manual_home("$paraminptr." + std::to_string(parameter.parameter_index)));
        }
    } else {
        for (const auto& argument : in->arguments) {
            if (!argument.indirect || argument.value.transport != ValueTransport::Direct) continue;
            for (const auto& piece : argument.pieces) {
                if (piece.callee_copies) continue;
                storage.buffers.push_back({(piece.indirect_value_bits + 7U) / 8U,
                    std::max(1U, argument.value.alignment_bits / 8U)});
                incoming_buffers.push_back(frame_address(tail_input_home(piece)));
            }
        }
    }
    for (const auto& argument : layout->call.arguments) {
        for (const auto* pieces : {&argument.pieces, &argument.shadows}) for (const auto& piece : *pieces) {
            if (piece.location.kind == LocationKind::Register) {
                const auto* endpoint = find_register_view(piece.location.reg);
                if (!endpoint) return reject("an argument has no physical register endpoint");
                if (!current_function_may_clobber(*endpoint)) {
                    const auto* original = tail_entry_parameter(*source_, value.call_arguments[argument.argument_index]);
                    const auto equivalent = [&](const auto& input) {
                        return same_tail_piece(input, piece, same_tail_register);
                    };
                    bool forwarded = !piece.indirect_value_bits && original && pieces == &argument.pieces;
                    if (forwarded && manual) {
                        const auto& input = manual->parameters[original->parameter_index].input;
                        const auto width = type_bits(hir_, manual->parameters[original->parameter_index].type);
                        forwarded = manual_direct_register(input) &&
                            std::ranges::any_of(manual_pieces(input, width), equivalent);
                    } else if (forwarded) {
                        forwarded = std::ranges::any_of(in->arguments[original->parameter_index].pieces, equivalent);
                    }
                    if (!forwarded) return reject("a tail argument endpoint is preserved by the caller contract");
                    tail.untouched.insert(&piece);
                }
            }
            if (!piece.indirect_value_bits) continue;
            if (pieces == &argument.shadows) {
                const auto primary = std::ranges::find(argument.pieces, piece.value_bit_offset,
                                                       &ValuePiece::value_bit_offset);
                if (primary != argument.pieces.end() && tail.buffers.contains(&*primary)) {
                    tail.buffers.emplace(&piece, tail.buffers.at(&*primary));
                    continue;
                }
            }
            const auto found = storage.take((piece.indirect_value_bits + 7U) / 8U,
                std::max(1U, argument.value.alignment_bits / 8U));
            if (!found) return reject("a by-address argument has no surviving copy storage");
            tail.buffers.emplace(&piece, found->buffer
                ? BoundaryAddress{register_operand(receive_pointer(call, incoming_buffers[*found->buffer], code, 64))}
                : abi_stack(machine::AbiStackArea::Incoming, found->stack_offset));
        }
    }
    for (const auto& implicit : layout->call.implicit_register_values) {
        const auto* view = find_register_view(implicit.reg);
        if (!view || !current_function_may_clobber(*view))
            return reject("an implicit tail argument register is unavailable or preserved by the caller contract");
    }
    if (!layout->results.empty() && layout->results.front().indirect)
        for (const auto& piece : layout->results.front().pieces)
            if (piece.location.kind == LocationKind::Register &&
                !current_function_may_clobber(*find_register_view(piece.location.reg)))
                return reject("a hidden result pointer would overwrite a preserved register");

    const auto direct_target = materialize_large_tail_target(call, code);
    select_call_arguments(value, call, layout, code, &tail);
    if (!call.fixed_arguments) return reject("the classified input pieces cannot be placed before frame release");
    call.uses.insert(call.uses.end(), delivered.begin(), delivered.end());
    if (std::holds_alternative<machine::RegisterOperand>(call.operands.front())) {
        const auto* target = tail_jump_register(call.uses);
        if (!target) return reject("no register can hold the target across frame restoration");
        const auto reg = manual_register(*target, 64);
        code.push_back(boundary_copy(reg, call.uses.front(), call));
        call.uses.front() = reg;
        call.operands.front() = direct_target ? machine::Operand{*direct_target} : register_operand(reg);
    }
    call.tail_transfer = true;
    call.defs.clear();
    call.result_slot.reset();
    return true;
}

std::optional<machine::SymbolOperand> MachineLowerer::materialize_large_tail_target(
    machine::Instruction& call, std::vector<machine::Instruction>& code) {
    if (!call.direct_callee || options_.code_model != CodeModel::Large) return std::nullopt;
    auto address = target_instruction(Opcode::GlobalAddress, call.location);
    address.inline_site = call.inline_site;
    auto symbol = std::get<machine::SymbolOperand>(call.operands.front());
    symbol.function = call.direct_callee;
    declare_symbol_address_scratch(address, symbol);
    const auto target = integer_temporary(machine::i64, call.location);
    address.defs.push_back(target);
    address.operands.push_back(symbol);
    code.push_back(std::move(address));
    call.operands.front() = register_operand(target);
    return symbol;
}

const RegisterView* MachineLowerer::tail_jump_register(std::span<const machine::Register> inputs) const {
    for (const auto name : {"r11", "r10", "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9"}) {
        const auto* view = find_register_view(name);
        if (!register_reserved(subtarget_.target(), options_, *abi_model(current_.abi), name) &&
            current_function_may_clobber(*view) &&
            std::ranges::none_of(inputs, [&](const auto& input) {
                return input.kind == machine::RegisterKind::Physical && input.id == view->storage_id;
            })) return view;
    }
    return nullptr;
}

machine::StackSlotId MachineLowerer::tail_input_home(const ValuePiece& piece) {
    for (const auto& [saved, home] : tail_input_homes_)
        if (same_tail_location(saved.location, piece.location, same_tail_register)) return home;
    const auto home = std::get<machine::StackSlotOperand>(boundary_snapshot(piece.value_bits, current_.location).base).slot;
    tail_input_homes_.emplace_back(piece, home);
    return home;
}

std::size_t manual_caller_offset(
    const ManualAbiPlan& plan, const ManualBoundary& boundary) {
    return plan.stack.home_space_size + boundary.stack_offset;
}

namespace {

// The registers a manual interface lets its body clobber: its ABI's
// volatile set, its explicit clobbers, and its direct outputs.
std::vector<std::string> manual_clobber_contract(
    const ManualAbiPlan& plan) {
    auto names = plan.abi_info->call_clobbers;
    names.insert(names.end(), plan.clobbers.begin(), plan.clobbers.end());
    const auto add = [&](const ManualBoundary& boundary) {
        if (boundary.kind == ManualBoundaryKind::DirectRegister &&
            boundary.register_view) {
            names.emplace_back(boundary.register_view->storage_name);
        }
        for (const auto& piece : boundary.register_pieces) {
            names.emplace_back(piece.register_view->storage_name);
        }
    };
    for (const auto& parameter : plan.parameters) {
        if (parameter.mode != ParameterMode::In) add(parameter.output);
    }
    add(plan.result.output);
    if (!plan.result.indirect_result_register.empty()) {
        names.push_back(plan.result.indirect_result_register);
    }
    return names;
}

bool names_register(const std::vector<std::string>& names,
                           const RegisterView& view) {
    return std::any_of(
        names.begin(), names.end(), [&](const std::string& name) {
            const auto* named = find_register_view(name);
            return named && shares_register_storage(view, *named);
        });
}

} // namespace

// Registers that carry the callee's inputs at a manual tail transfer.
std::vector<const RegisterView*> manual_tail_inputs(
    const ManualAbiPlan& callee) {
    std::vector<const RegisterView*> inputs;
    const auto add = [&](const ManualBoundary& boundary) {
        if (boundary.register_view) {
            inputs.push_back(boundary.register_view);
        }
        for (const auto& piece : boundary.register_pieces) {
            inputs.push_back(piece.register_view);
        }
    };
    for (const auto& parameter : callee.parameters) {
        add(parameter.input);
        if (parameter.output.is_indirect()) add(parameter.output);
    }
    if (callee.result.output.kind ==
        ManualBoundaryKind::IndirectRegister) {
        add(callee.result.output);
    }
    return inputs;
}

// A register the caller may clobber that holds an indirect tail target
// across the frame teardown without disturbing a callee input.
const RegisterView* manual_tail_jump_register(
    const machine::Function& function, const ManualAbiPlan& caller,
    const ManualAbiPlan& callee, std::span<const machine::Register> delivered) {
    const auto inputs = manual_tail_inputs(callee);
    for (const auto& name : manual_clobber_contract(caller)) {
        const auto* view = find_register_view(name);
        if (!view || view->register_class != RegisterClass::integer ||
            view->storage_name == "rsp" || view->storage_name == "rbp" ||
            std::ranges::any_of(delivered, [&](auto reg) { return reg.id == view->storage_id; }) ||
            std::ranges::any_of(
                function.callee_saved_registers,
                [&](machine::PhysicalRegisterId saved) {
                    return saved.value == view->storage_id;
                }) ||
            std::ranges::any_of(
                inputs, [&](const RegisterView* input) {
                    return shares_register_storage(*view, *input);
                })) {
            continue;
        }
        return find_register_view(view->storage_name);
    }
    return nullptr;
}

namespace {

std::string_view tail_preservation_failure(
    const hir::Module& module, const DynamicAbiPlans& dynamic_plans,
    const machine::Function& function, const machine::Instruction& call) {
    if (call.noreturn_call) return {};
    const auto& own_ranges = dynamic_plans.preserved_ranges(module, function.source);
    const auto callee_ranges = call_preserved_ranges(module, dynamic_plans, call);
    for (unsigned storage = 0; storage < own_ranges.size(); ++storage) {
        const auto own = own_ranges[storage];
        const auto preserved = callee_ranges[storage];
        if (!preserved.contains(own)) {
            return preserved.begin == preserved.end
                ? "the callee clobber contract exceeds the caller contract"
                : "the callee preserves fewer register bits than the caller";
        }
    }
    return {};
}

// Both sides have manual interfaces. The transfer is valid when the
// callee's inputs are register values the caller frame need not
// restore, results and stack cleanup coincide, and the callee's clobbers
// stay within the caller's contract.
std::string_view manual_tail_call_failure(
    const hir::Module& module, const DynamicAbiPlans& dynamic_plans,
    const machine::Function& function,
    const machine::Instruction& call,
    const machine::Instruction& result,
    const ManualAbiPlan& caller,
    const ManualAbiPlan& callee) {
    if (!caller.valid || !callee.valid || !caller.abi_info ||
        !callee.abi_info) {
        return "the caller or callee manual ABI plan is invalid";
    }
    if (caller.abi_info->return_address_bytes !=
        callee.abi_info->return_address_bytes) {
        return "caller and callee return-address layouts differ";
    }
    if (callee.abi_info->stack_alignment == 0 ||
        caller.abi_info->stack_alignment %
                callee.abi_info->stack_alignment != 0) {
        return "caller and callee stack alignments are incompatible";
    }
    const auto popped = [](const ManualAbiPlan& plan) {
        return plan.callee_cleanup ? plan.stack.outgoing_area_size
                                   : std::uint64_t{0};
    };
    if (popped(caller) != popped(callee)) {
        return "caller and callee stack cleanup differ";
    }
    if (callee.stack.home_space_size + callee.stack.extent >
        caller.stack.home_space_size + caller.stack.extent) {
        return "the callee requires more incoming stack space than the caller provides";
    }
    if (caller.x87.has_x87 || callee.x87.has_x87) {
        return "x87 stack endpoints require a fixed call boundary";
    }
    if (std::any_of(function.stack_slots.begin(), function.stack_slots.end(),
                    [](const auto& slot) { return slot.hard_register.has_value(); })) {
        return "hard-register values require restoration after the call";
    }
    const auto outputs = [](const ManualAbiPlan& plan) {
        return std::ranges::any_of(
            plan.parameters, [](const ManualParameterPlan& parameter) {
                return parameter.mode != ParameterMode::In;
            });
    };
    if (outputs(caller) || outputs(callee)) {
        return "output-capable parameters are not forwarded";
    }
    for (const auto& parameter : callee.parameters) {
        if (parameter.input.is_stack()) {
            return "a tail argument is passed on the stack";
        }
        if (parameter.input.is_indirect()) {
            return "a tail argument is passed by address";
        }
    }

    if (caller.result.present != callee.result.present) {
        return "caller and callee results differ";
    }
    if (!caller.result.present) {
        if (!call.defs.empty() || !result.uses.empty()) {
            return "a void tail transfer carries a result";
        }
    } else {
        if (caller.result.type != callee.result.type ||
            call.defs.size() != 1 || result.uses.size() != 1 ||
            call.defs.front() != result.uses.front()) {
            return "the result is not forwarded unchanged";
        }
        const auto& mine = caller.result.output;
        const auto& theirs = callee.result.output;
        const auto same_storage = [](const RegisterView* left,
                                     const RegisterView* right) {
            return left && right && left->storage_id == right->storage_id;
        };
        bool same = false;
        if (mine.is_indirect() || theirs.is_indirect()) {
            // The caller forwards its result address: the transfer
            // reloads it into a register endpoint, and a stack endpoint
            // must already hold it where the callee looks.
            same = mine.is_indirect() && theirs.is_indirect() &&
                   caller.result.indirect_result_register ==
                       callee.result.indirect_result_register &&
                   (theirs.kind == ManualBoundaryKind::IndirectRegister ||
                    (mine.kind == ManualBoundaryKind::IndirectStack &&
                     manual_caller_offset(caller, mine) ==
                         manual_caller_offset(callee, theirs)));
        } else if (mine.kind != theirs.kind) {
            same = false;
        } else if (mine.kind == ManualBoundaryKind::DirectRegister) {
            same = same_storage(mine.register_view, theirs.register_view);
        } else if (mine.kind == ManualBoundaryKind::RegisterPieces) {
            same = std::ranges::equal(
                mine.register_pieces, theirs.register_pieces,
                [&](const ManualRegisterPiece& left,
                    const ManualRegisterPiece& right) {
                    return same_storage(left.register_view,
                                        right.register_view) &&
                           left.value_bit_offset ==
                               right.value_bit_offset &&
                           left.value_bits == right.value_bits &&
                           left.carrier_bits == right.carrier_bits;
                });
        } else if (mine.kind == ManualBoundaryKind::Stack) {
            // The callee writes the result slot the caller's caller
            // reserved.
            same = manual_caller_offset(caller, mine) ==
                   manual_caller_offset(callee, theirs);
        }
        if (!same) {
            return "caller and callee result locations are incompatible";
        }
    }

    const auto allowed = manual_clobber_contract(caller);
    for (const auto* input : manual_tail_inputs(callee)) {
        if (!names_register(allowed, *input)) {
            return "a tail argument endpoint is preserved by the caller contract";
        }
        if (std::ranges::any_of(
                function.callee_saved_registers,
                [&](machine::PhysicalRegisterId saved) {
                    return saved.value == input->storage_id;
                })) {
            return "a tail argument endpoint conflicts with caller restoration";
        }
    }
    if (const auto failure = tail_preservation_failure(module, dynamic_plans, function, call);
        !failure.empty()) return failure;
    if (!call.direct_callee &&
        !manual_tail_jump_register(function, caller, callee)) {
        return "no register the caller may clobber can hold the tail target";
    }
    return {};
}

} // namespace

// A tail call can reuse its incoming area once every possibly aliasing
// argument read has finished. The remaining loads may read local homes.
std::optional<std::vector<std::size_t>> sibling_stack_stores(
    const std::vector<machine::Instruction>& code, std::size_t call,
    std::vector<std::uint64_t> offsets) {
    std::vector<std::size_t> stores;
    while (!offsets.empty() && call != 0) {
        const auto& step = code[--call];
        if (step.opcode == Opcode::OutgoingStore) {
            const auto offset = std::get<machine::ImmediateOperand>(step.operands[1]).value;
            const auto found = std::ranges::find(offsets, offset);
            if (found == offsets.end()) return std::nullopt;
            offsets.erase(found);
            stores.push_back(call);
        } else if (step.kind == machine::InstructionKind::Call || step.may_store ||
                   step.has_side_effects ||
                   (step.may_load && std::ranges::none_of(step.operands, [](const auto& operand) {
                       return std::holds_alternative<machine::StackSlotOperand>(operand);
                   }))) {
            return std::nullopt;
        }
    }
    if (!offsets.empty()) return std::nullopt;
    return stores;
}

namespace {

// The return behind the call at `position` if the code between them only
// carries the call's results, and the return reads each where the call left it.
std::optional<std::size_t> result_return(const machine::Function& function,
                                         const std::vector<machine::Instruction>& code, std::size_t position) {
    std::unordered_map<std::size_t, std::size_t> origin;
    for (const auto& def : code[position].defs) {
        if (def.kind != machine::RegisterKind::Physical) return std::nullopt;
        origin[def.id] = def.id;
    }
    for (auto at = position + 1; !origin.empty() && at < code.size(); ++at) {
        const auto& step = code[at];
        if (step.kind == machine::InstructionKind::Return) {
            const bool same = step.uses.size() == code[position].defs.size() &&
                std::ranges::all_of(step.uses, [&](machine::Register reg) {
                    const auto unit = register_unit(function, reg);
                    const auto found = unit ? origin.find(*unit) : origin.end();
                    return found != origin.end() && found->first == found->second;
                });
            return same ? std::optional{at} : std::nullopt;
        }
        if (step.opcode == Opcode::IntrinsicNoop || step.opcode == Opcode::LifetimeEnd) continue;
        if ((step.kind != machine::InstructionKind::Copy && step.opcode != Opcode::Reinterpret &&
             step.opcode != Opcode::Freinterpret) || step.defs.size() != 1 || step.uses.size() != 1) return std::nullopt;
        const auto to = register_unit(function, step.defs.front());
        const auto from = register_unit(function, step.uses.front());
        const auto found = from ? origin.find(*from) : origin.end();
        if (!to || found == origin.end()) return std::nullopt;
        const auto source = found->second;
        origin[*to] = source;
    }
    return std::nullopt;
}

} // namespace

// Why the call at `position` of `code` cannot leave as a tail call, if it
// cannot.
std::string_view tail_call_failure(
    const hir::Module& module, const ManualAbiPlans& manual_plans,
    const DynamicAbiPlans& dynamic_plans, const Subtarget& subtarget,
    const CompilerOptions& options, bool dynamic_stack,
    const machine::Function& function,
    const std::vector<machine::Instruction>& code, std::size_t position) {
    const auto& call = code[position];
    if (call.tail_transfer) return {};
    if (!options.optimize_sibling_calls && !call.must_tail) {
        return "sibling-call optimization is disabled";
    }
    if (!call.must_tail && call.may_access_frame) {
        return "the callee may access the caller's frame";
    }
    const auto* caller_manual = manual_plans.find(function.source);
    const auto* callee_manual = manual_plans.find(call.direct_callee, call.call_signature);
    if (bool(caller_manual) != bool(callee_manual))
        return "only one of the caller and callee has manual ABI endpoints";
    // The return reads the call's result, or the register in which a copy,
    // removed or still there, places it.
    auto next = position + 1;
    auto result_value = call.defs.size() == 1
        ? std::optional{call.defs.front()} : std::nullopt;
    if (result_value && result_value->kind == machine::RegisterKind::Physical &&
        next < code.size() && code[next].kind == machine::InstructionKind::Copy &&
        code[next].uses.front() == *result_value &&
        code[next].defs.front().kind == machine::RegisterKind::Virtual) {
        result_value = code[next++].defs.front();
    }
    if (next + 1 < code.size() && call.defs.size() == 1 &&
        fixed_register_copy(code[next]) &&
        result_value && code[next].uses.front() == *result_value &&
        code[next + 1].uses.size() == 1 &&
        code[next + 1].uses.front() == code[next].defs.front()) {
        ++next;
    }
    const auto returned = result_return(function, code, position);
    if (returned) next = *returned;
    if (next >= code.size()) {
        return "the call is indirect or is not immediately returned";
    }
    const auto& result = code[next];
    const bool forwarded = returned || (result_value && result.uses.size() == 1 &&
        (same_storage(function, *result_value, result.uses.front()) ||
         (next > position + 1 && fixed_register_copy(code[next - 1]) &&
          code[next - 1].uses.front() == *result_value &&
          code[next - 1].defs.front() == result.uses.front())));
    if (options.code_model == CodeModel::Large) {
        return "the large code model requires an indirect transfer";
    }
    if (dynamic_stack) {
        return "the caller has dynamic stack storage";
    }
    if (call.kind != machine::InstructionKind::Call ||
        result.kind != machine::InstructionKind::Return ||
        call.operands.empty()) {
        return "the call is indirect or is not immediately returned";
    }
    if (caller_manual && callee_manual && !call.fixed_arguments) {
        return manual_tail_call_failure(
            module, dynamic_plans, function, call, result, *caller_manual, *callee_manual);
    }
    if (caller_manual || callee_manual) {
        return "manual tail transfer was not selected";
    }
    if (const auto failure = tail_preservation_failure(module, dynamic_plans, function, call);
        !failure.empty()) return failure;
    const auto& caller = module.function(function.source);
    const auto signature = hir::call_signature(module, call.direct_callee, call.call_signature);
    if (!signature) return "the callee signature is unavailable";
    const auto& callee = *signature;
    if (!call.direct_callee) {
        // The jump reads its target after the frame has been released.
        // A slot or a restored register cannot carry it across that step.
        const auto* target = std::get_if<machine::RegisterOperand>(&call.operands.front());
        const auto unit = target ? register_unit(function, target->value) : std::nullopt;
        const auto& kept = dynamic_plans.preserved_ranges(module, function.source);
        if (!unit || *unit >= kept.size() || kept[*unit].begin != kept[*unit].end ||
            !call.fixed_arguments || call.must_tail || !is_void(module, callee.result_type) ||
            !is_void(module, caller.result_type) || std::ranges::any_of(function.callee_saved_registers,
                [&](auto reg) { return reg.value == *unit; }))
            return "the call is indirect or is not immediately returned";
    }
    const auto* caller_plan = dynamic_plans.find(caller.id);
    const auto* callee_plan = call.direct_callee ? dynamic_plans.find(*call.direct_callee) : nullptr;
    if (callee.variadic) {
        return "the callee is variadic";
    }
    if (caller.variadic && !caller.variadic_bindings.empty()) {
        return "the caller's variadic state addresses its frame or "
               "incoming arguments";
    }
    if (std::any_of(function.stack_slots.begin(), function.stack_slots.end(),
                    [](const auto& slot) { return slot.hard_register.has_value(); })) {
        return "hard-register values require restoration after the call";
    }

    const auto stable_signature = [&](const hir::FunctionSignature& entity) -> std::optional<SignatureLayout> {
        const auto* abi = abi_model(entity.abi);
        if (!abi) return std::nullopt;
        std::vector<AbiValue> arguments;
        const auto count = call.call_argument_types.size();
        arguments.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            const auto type = call.call_argument_types[index];
            const bool by_reference =
                index < entity.parameters.size() &&
                entity.parameters[index].mode != ParameterMode::In;
            arguments.push_back(
                automatic_value(module, type, *abi, by_reference));
        }
        std::vector<AbiValue> results;
        if (!is_void(module, entity.result_type))
            results.push_back(abi_value_for(module, entity.result_type, *abi));
        return classify_abi_layout(
            *abi, arguments, results,
            entity.variadic
                ? std::optional<std::size_t>(
                      entity.parameters.size())
                : std::nullopt,
            subtarget.abi_features());
    };
    const auto caller_stable = stable_function_layout(module, caller, subtarget);
    const auto callee_stable = stable_signature(callee);
    if ((!caller_plan && !caller_stable) ||
        (!callee_plan && !callee_stable)) {
        return "the caller or callee ABI could not be classified";
    }
    const auto* caller_abi = abi_model(caller.abi);
    const auto* callee_abi = abi_model(callee.abi);
    if (!caller_abi || !callee_abi) {
        return "the caller or callee ABI model is unavailable";
    }
    // A tail jump reuses the caller's incoming stack region.  In
    // particular, a register-only Microsoft x64 call still needs its
    // 32-byte home area; register transport alone cannot prove that the
    // region exists.  Compare classified extents so user-defined ABI
    // models follow the same rule as shipped ones.
    const auto caller_incoming_size = caller_plan
        ? caller_plan->call.used_stack_size
        : caller_stable->call.used_stack_size;
    const auto callee_incoming_size = callee_plan
        ? callee_plan->call.used_stack_size
        : callee_stable->call.used_stack_size;
    if (callee_incoming_size > caller_incoming_size) {
        return "the callee requires more incoming stack space than the caller provides";
    }
    if (caller_abi->return_address_bytes !=
        callee_abi->return_address_bytes) {
        return "caller and callee return-address layouts differ";
    }
    if (callee_abi->stack_alignment == 0 ||
        caller_abi->stack_alignment % callee_abi->stack_alignment != 0) {
        return "caller and callee stack alignments are incompatible";
    }
    const bool caller_void = is_void(module, caller.result_type);
    const bool callee_void = is_void(module, callee.result_type);
    if (caller_void) {
        if (!result.uses.empty()) return "a void tail transfer carries a result";
        // The caller drops a result in ordinary registers. An x87 result
        // would stay on the register stack.
        const auto* dropped = callee_void ? nullptr
            : callee_plan && callee_plan->result ? &*callee_plan->result
            : callee_stable && !callee_stable->results.empty() ? &callee_stable->results.front() : nullptr;
        if (!callee_void && (!dropped || !*dropped || dropped->indirect || dropped->stack_size != 0 ||
                !std::ranges::all_of(dropped->pieces, [](const auto& piece) {
                    const auto* view = piece.location.kind == LocationKind::Register
                        ? find_register_view(piece.location.reg) : nullptr;
                    return view && view->register_class != RegisterClass::x87;
                }))) return "the caller cannot drop the callee's result";
    } else if (callee_void) {
        return "caller and callee results differ";
    } else {
        if (caller.result_type != callee.result_type ||
            (!forwarded && !(call.forwards_result && result.uses.empty()))) {
            return "the result is not forwarded unchanged";
        }
        const auto* caller_result = caller_plan && caller_plan->result
            ? &*caller_plan->result
            : caller_stable && !caller_stable->results.empty()
                ? &caller_stable->results.front() : nullptr;
        const auto* callee_result = callee_plan && callee_plan->result
            ? &*callee_plan->result
            : callee_stable && !callee_stable->results.empty()
                ? &callee_stable->results.front() : nullptr;
        if (call.forwards_result && callee_result && callee_result->indirect) {
            for (const auto& piece : callee_result->pieces) {
                const auto* view = piece.location.kind == LocationKind::Register
                    ? find_register_view(piece.location.reg) : nullptr;
                if (!view || std::ranges::any_of(function.callee_saved_registers,
                        [&](auto reg) { return reg.value == view->storage_id; }))
                    return "a hidden result pointer conflicts with caller restoration";
            }
        } else {
            if (!caller_result || !callee_result || !*caller_result ||
                !*callee_result || caller_result->indirect ||
                callee_result->indirect || caller_result->stack_size != 0 ||
                callee_result->stack_size != 0 ||
                caller_result->pieces.size() != callee_result->pieces.size() ||
                (caller_result->pieces.size() != 1 && !returned)) {
                return "the result does not use the same register pieces";
            }
            for (std::size_t index = 0; index < caller_result->pieces.size(); ++index) {
                const auto& mine = caller_result->pieces[index];
                const auto& theirs = callee_result->pieces[index];
                const auto* caller_view = mine.location.kind == LocationKind::Register
                    ? find_register_view(mine.location.reg) : nullptr;
                const auto* callee_view = theirs.location.kind == LocationKind::Register
                    ? find_register_view(theirs.location.reg) : nullptr;
                if (!caller_view || !callee_view || caller_view->storage_id != callee_view->storage_id ||
                    caller_view->bit_offset != callee_view->bit_offset ||
                    mine.value_bit_offset != theirs.value_bit_offset || mine.value_bits != theirs.value_bits ||
                    mine.carrier_bits != theirs.carrier_bits || mine.extension != theirs.extension ||
                    mine.promotion != theirs.promotion) {
                    return "caller and callee result registers are incompatible";
                }
            }
        }
    }

    const auto& locations = callee_plan
        ? callee_plan->call.arguments : callee_stable->call.arguments;
    const auto pieces = [&](std::size_t index) -> std::size_t {
        return call.call_argument_pieces.empty() ? 1U : call.call_argument_pieces[index];
    };
    std::size_t operands = 1;
    for (std::size_t index = 0; index < call.call_argument_types.size(); ++index) operands += pieces(index);
    if (locations.size() != call.call_argument_types.size() || call.operands.size() != operands) {
        return "call operands disagree with the callee ABI layout";
    }
    std::unordered_set<std::uint32_t> restored;
    for (const auto physical : function.callee_saved_registers) {
        restored.insert(physical.value);
    }
    std::vector<std::uint64_t> incoming_offsets;
    std::size_t next_operand = 1;
    for (std::size_t index = 0; index < locations.size(); ++index) {
        const auto first = std::exchange(next_operand, next_operand + pieces(index));
        const auto& location = locations[index];
        // Selection has placed the pieces of a floating value or a record.
        if (call.fixed_arguments && !location.indirect && location.pieces.size() == pieces(index) &&
            std::ranges::all_of(location.pieces, [](const auto& piece) {
                return piece.location.kind == LocationKind::Register;
            })) {
            for (std::size_t part = 0; part < location.pieces.size(); ++part) {
                const auto* source = std::get_if<machine::RegisterOperand>(&call.operands[first + part]);
                const auto* endpoint = find_register_view(location.pieces[part].location.reg);
                if (!source || !endpoint || endpoint->register_class == RegisterClass::x87 ||
                    source->value != machine::Register::physical_register({endpoint->storage_id}, source->value.mode) ||
                    restored.contains(endpoint->storage_id))
                    return "a tail argument endpoint conflicts with caller restoration";
            }
            continue;
        }
        const auto& operand = call.operands[first];
        const auto* source = std::get_if<machine::RegisterOperand>(&operand);
        const auto type = call.call_argument_types[index];
        // A register output argument is the caller's own transport
        // pointer; an output cell of this frame never reaches here.
        const bool reference = index < callee.parameters.size() &&
            callee.parameters[index].mode != ParameterMode::In;
        if ((!reference && (is_aggregate(module, type) ||
                            is_vector(module, type) || is_floating(module, type))) ||
            location.indirect || location.pieces.size() != 1) {
            return "a tail argument is not a direct scalar value";
        }
        const auto& piece = location.pieces.front();
        if (piece.location.kind == LocationKind::Stack) {
            if (!call.direct_callee) return "an indirect tail call needs a stack argument";
            const auto* offset = std::get_if<machine::ImmediateOperand>(&operand);
            if (!call.fixed_arguments || !offset || offset->value != piece.location.stack_offset)
                return "a tail stack argument has no selected outgoing store";
            incoming_offsets.push_back(offset->value);
            continue;
        }
        if (!source || source->value.mode.bits > 64 || piece.location.kind != LocationKind::Register)
            return "a tail argument is not a direct scalar value";
        const auto* endpoint = find_register_view(piece.location.reg);
        if (!endpoint ||
            endpoint->register_class != RegisterClass::integer ||
            restored.contains(endpoint->storage_id)) {
            return "a tail argument endpoint conflicts with caller restoration";
        }
    }
    if (!sibling_stack_stores(code, position, std::move(incoming_offsets)))
        return "tail stack stores would overwrite an argument that is still being read";
    return {};
}

} // namespace cross::x86_64
