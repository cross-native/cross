// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/naked.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/register_file.hpp"
#include "backend/native/variable_locations.hpp"
#include "common/control_flow.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/expansion_audit.hpp"
#include "target/x86_64/expansion_registers.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/final_words.hpp"
#include "target/x86_64/frame.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/vector_forms.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

namespace {

const RegisterView* preserved_view(const std::vector<std::string>& names,
                                   const RegisterView& candidate) {
    for (const auto& name : names) {
        const auto* view = find_register_view(name);
        if (view && shares_register_storage(candidate, *view)) return view;
    }
    return nullptr;
}

// The instruction that reads a return block's result: the copy that places
// it in its result register, or else the return itself.
std::optional<std::size_t> result_reader(const machine::Block& block) {
    const auto size = block.instructions.size();
    if (size == 0) return std::nullopt;
    const auto& returned = block.instructions.back();
    if (returned.kind != machine::InstructionKind::Return ||
        returned.uses.size() != 1) {
        return std::nullopt;
    }
    if (returned.uses.front().kind == machine::RegisterKind::Virtual) {
        return size - 1;
    }
    if (size < 2 || !fixed_register_copy(block.instructions[size - 2]) ||
        block.instructions[size - 2].defs.front() != returned.uses.front()) {
        return std::nullopt;
    }
    return size - 2;
}

} // namespace

// An expansion that needs fixed registers must find them in the contract
// of a naked function and free of its bound objects: no choice of other
// registers helps there.
bool MachineLowerer::check_fixed_registers(std::unordered_set<unsigned> writable) {
    const auto errors = diagnostics_.errors();
    const auto bound = [&](const machine::Instruction& op) -> unsigned {
        const auto slot = std::get<machine::StackSlotOperand>(op.operands.front()).slot;
        return machine_register_view(*current_.stack_slots[slot.value].hard_register)->storage_id;
    };
    const auto refuse = [&](const machine::Instruction& op, unsigned id, const std::string& reason) {
        diagnostics_.error(op.location, "operation requires register '" +
            std::string(canonical_storage_view({id})->name) + "'" + reason);
    };
    machine::for_each_instruction(current_, [&](const machine::Instruction& op) {
        if (op.opcode == Opcode::FixedStore) writable.insert(bound(op));
    });
    // The registers that expansions have written since the body did.
    using Taken = std::map<unsigned, const machine::Instruction*>;
    std::vector<Taken> outgoing(current_.blocks.size());
    const auto walk = [&](const machine::Block& block, bool report) {
        Taken taken;
        for (const auto from : block.predecessors) taken.insert(outgoing[from.value].begin(), outgoing[from.value].end());
        const auto read = [&](unsigned id) {
            if (const auto it = taken.find(id); report && it != taken.end())
                refuse(*it->second, id, ", which holds a bound object");
        };
        for (const auto& op : block.instructions) {
            if (op.opcode == Opcode::FixedLoad) read(bound(op));
            if (op.fixed_form || &op == &block.instructions.back())
                for (const auto use : op.uses) if (use.kind == machine::RegisterKind::Physical) read(use.id);
            if (op.opcode == Opcode::FixedStore) taken.erase(bound(op));
            const auto write = [&](machine::Register reg) {
                if (reg.kind != machine::RegisterKind::Physical || reg.id == flags_storage.value) return;
                // The source names what these write.
                if (op.fixed_form || op.patch) {
                    taken.erase(reg.id);
                    return;
                }
                if (report && !writable.contains(reg.id))
                    refuse(op, reg.id, " outside the naked function's clobber contract");
                taken.emplace(reg.id, &op);
            };
            for (const auto* regs : {&op.defs, &op.clobbers}) for (const auto reg : *regs) write(reg);
        }
        return taken;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t i = 0; i < outgoing.size(); ++i)
            for (const auto& [id, op] : walk(current_.blocks[i], false)) changed |= outgoing[i].emplace(id, op).second;
    }
    for (const auto& block : current_.blocks) (void)walk(block, true);
    return diagnostics_.errors() == errors;
}

// An explicit load may stay in the register it reads even when that
// register is not available as scratch. Other values can use a binding
// only if the body writes it and the old value is dead.
void MachineLowerer::allocate_naked() {
    const auto& entity = hir_.function(current_.source);
    const auto unit = [](std::string_view name) -> std::optional<machine::PhysicalRegisterId> {
        if (const auto* reg = find_register_view(name)) return machine::PhysicalRegisterId{reg->storage_id};
        return {};
    };
    // Straight runs of fixed instructions have no values to color.
    bool fixed = true;
    bool reads_flags = false;
    machine::for_each_instruction(current_, [&](const machine::Instruction& op) {
        if (!op.fixed_form) {
            if (op.kind != machine::InstructionKind::Unreachable) fixed = false;
            return;
        }
        reads_flags |= std::ranges::find(op.fixed_form->form->implicit_reads, "flags") !=
                       op.fixed_form->form->implicit_reads.end();
    });
    if (fixed) return;
    auto file = native::build_register_file(subtarget_.target(), options_, *abi_model(entity.abi), unit);
    file.units.resize(std::max<std::size_t>(file.units.size(), flags_storage.value + 1));
    native::DenseSet reserved(file.units.size());
    file.reserved.each([&](auto id) { reserved.insert(id); });
    file.reserved = std::move(reserved);
    std::unordered_set<unsigned> scratch;
    for (const auto& name : entity.clobbers) {
        const auto id = unit(name);
        if (id && !file.reserved.contains(id->value)) scratch.insert(id->value);
    }
    const auto bound = [&](const RegisterView& view) {
        return std::ranges::any_of(current_.stack_slots, [&](const auto& slot) {
            return slot.hard_register && machine_register_view(*slot.hard_register)->storage_id == view.storage_id;
        });
    };
    const auto reserve_temp = [&](machine::Instruction& op, RegisterClass cls) {
        for (const auto& name : entity.clobbers) {
            const auto* view = find_register_view(name);
            if (!view || view->register_class != cls || file.reserved.contains(view->storage_id) || bound(*view)) continue;
            op.clobbers.push_back(machine::Register::physical_register(
                {view->storage_id}, cls == RegisterClass::integer ? machine::i64 : machine::i128));
            return true;
        }
        diagnostics_.error(op.location, "operation requires another matching register in the naked caller's clobber contract");
        return false;
    };
    // Every value gets a register here. What an operation would clobber to
    // reach a stack home stays free, except where LEA cannot scale an index.
    for (auto& block : current_.blocks)
        for (auto& op : block.instructions)
            if (!op.fixed_form && op.opcode != Opcode::IndexedAddress)
                std::erase_if(op.clobbers, [](auto reg) { return reg.id != flags_storage.value; });
    if (!check_fixed_registers(scratch)) return;
    const auto count = current_.virtual_registers.size();
    std::vector<std::optional<unsigned>> input(count), output(count);
    for (auto& block : current_.blocks) {
        for (auto& op : block.instructions) {
            if (op.opcode == Opcode::Fcopysign) {
                if (!reserve_temp(op, RegisterClass::simd)) return;
            } else if (op.opcode == Opcode::Sitofp || op.opcode == Opcode::Uitofp ||
                       op.opcode == Opcode::Fptosi || op.opcode == Opcode::Fptoui) {
                const auto bits = op.uses.front().mode.bits;
                if ((op.opcode == Opcode::Uitofp || (op.opcode == Opcode::Sitofp && bits < 32)) &&
                    !reserve_temp(op, RegisterClass::integer)) return;
                if (op.opcode == Opcode::Fptoui && op.defs.front().mode.bits == 64 &&
                    !reserve_temp(op, RegisterClass::simd)) return;
            }
            if (reads_flags && !op.fixed_form && op.kind == machine::InstructionKind::Target) {
                const auto base = base_opcode(op.opcode);
                if (base == Opcode::Add || base == Opcode::Sub || base == Opcode::And ||
                    base == Opcode::Or || base == Opcode::Xor || base == Opcode::Mul ||
                    base == Opcode::Shl || base == Opcode::ShrS || base == Opcode::ShrU)
                    op.clobbers.push_back(machine::Register::physical_register(flags_storage, machine::i64));
            }
            if (!op.fixed_form) select_allocation_operands(op, false, {});
            for (const auto& operand : op.operands) {
                const auto* home = std::get_if<machine::StackSlotOperand>(&operand);
                if (home && !current_.stack_slots[home->slot.value].hard_register) {
                    diagnostics_.error(op.location, "a naked function cannot use an automatic stack object");
                    return;
                }
            }
            if (op.opcode == Opcode::FixedLoad || op.opcode == Opcode::FixedStore) {
                const auto slot = std::get<machine::StackSlotOperand>(op.operands.front()).slot;
                const auto* view = machine_register_view(*current_.stack_slots[slot.value].hard_register);
                const auto storage = view->storage_id;
                op.kind = machine::InstructionKind::Copy;
                if (op.opcode == Opcode::FixedLoad) {
                    const auto result = op.defs.front();
                    input[result.id] = storage;
                    op.uses.push_back(machine::Register::physical_register({storage}, result.mode));
                    // Vector expansions take a fixed input for their own.
                    if (!op.has_side_effects && !view->bit_offset && view->register_class == RegisterClass::integer) {
                        op.opcode = {};
                        op.operands.clear();
                    }
                } else {
                    if (!file.reserved.contains(storage)) scratch.insert(storage);
                    else if (op.uses.front().kind == machine::RegisterKind::Virtual)
                        output[op.uses.front().id] = storage;
                    op.defs.push_back(machine::Register::physical_register({storage}, op.uses.front().mode));
                }
            }
        }
    }
    // A reservation bars automatic assignment. Explicit reads and
    // writes may still use their own storage, including an alias.
    for (const auto reg : input) if (reg) file.reserved.erase(*reg);
    for (const auto reg : output) if (reg) file.reserved.erase(*reg);
    file.classes.resize(2);
    for (const auto& reg : file.units) {
        if (!reg.bits || (reg.register_class != "integer" && reg.register_class != "simd")) continue;
        auto& colors = file.classes[reg.register_class == "simd"].order;
        colors.push_back({static_cast<std::uint16_t>(reg.id.value)});
    }
    file.class_rules = {{machine::VirtualRegisterClass::Integer, 1, 64, 0},
                        {machine::VirtualRegisterClass::Floating, 1, 64, 1},
                        {machine::VirtualRegisterClass::Vector, 1, 512, 1}};
    native::read_bound_registers(current_, file, phi_instruction);
    native::AllocationPolicy policy;
    policy.priority = native::AllocationPriority::Degree;
    policy.is_phi = phi_instruction;
    policy.track_fixed_operands = policy.read_bound_registers = true;
    policy.preferred_uses = [](const auto& op) {
        return op.uses.empty() ? std::vector<std::size_t>{} : std::vector<std::size_t>{0};
    };
    policy.constraints = [](const machine::Instruction& op) {
        native::InstructionConstraints result;
        if (!variable_shift(op.opcode).empty())
            result.distinct.emplace_back(op.defs.front(), op.uses.back());
        if (op.opcode == Opcode::Popcount)
            result.distinct.emplace_back(op.defs.front(), op.uses.front());
        if (op.opcode == Opcode::Fcopysign) {
            result.distinct.emplace_back(op.defs.front(), op.clobbers.front());
            result.distinct.emplace_back(op.uses.front(), op.clobbers.front());
        }
        return result;
    };
    auto problem = native::build_allocation_problem(current_, file, policy);
    for (unsigned i = 0; i < count; ++i) {
        auto& value = problem.values[i];
        std::erase_if(value.candidates, [&](auto color) {
            return input[i] != color.first && output[i] != color.first && !scratch.contains(color.first);
        });
    }
    native::CallPreservation own;
    own.preserved_bits.resize(file.units.size());
    (void)native::color_registers(current_, file, own, policy, problem);
    for (auto& block : current_.blocks) {
        for (auto& op : block.instructions) {
            if (op.opcode == Opcode::FixedLoad || op.opcode == Opcode::FixedStore) {
                op.kind = machine::InstructionKind::Target;
                if (op.opcode == Opcode::FixedLoad) op.uses.clear();
                else op.defs.clear();
            }
            for (const auto def : op.defs) {
                if (def.kind == machine::RegisterKind::Virtual && !current_.virtual_register_assignments[def.id]) {
                    diagnostics_.error(op.location, "operation requires another matching register in the naked caller's clobber contract");
                    return;
                }
            }
        }
    }
    resolve_fixed_scalar_memory();
    materialize_scalar_spills();
    materialize_simd_operands();
    prepare_edge_programs();
}

void MachineLowerer::allocate_registers() {
    place_fixed_constants();
    if (temps_.changed) for (auto& block : current_.blocks) {
        for (auto& op : block.instructions) {
            if (op.kind == machine::InstructionKind::Call) continue;
            for (auto& reg : op.clobbers)
                if (reg.kind == machine::RegisterKind::Physical) reg = temps_(reg);
        }
    }
    if (!allocates_registers()) {
        // Stack expansion reads undefined inputs like any other home.
        // Let them participate in slot coloring before dropping their
        // implicit defs. A fixed scratch could not hold a wide input
        // and would appear live before the instruction that uses it.
        if (!options_.register_allocation) share_temporary_homes();
        native::erase_implicit_defs(current_);
        return;
    }
    // The expansion checks still need the start of each undefined
    // input's live range. Drop the markers after the last check.
    native::place_implicit_defs(current_, phi_instruction);
    allocate_values();
}

void MachineLowerer::share_temporary_homes() {
    if (current_.calls_returns_twice) return;
    auto homes = spill_homes();
    const auto required = native::required_allocation_homes(current_);
    for (std::size_t id = 0; id < homes.size(); ++id)
        if (required.contains(id) || current_.virtual_register_assignments[id] ||
            current_.virtual_register_classes[id] == machine::VirtualRegisterClass::Memory)
            homes[id].reset();
    // The debugger describes parameter homes for the whole function.
    for (const auto& op : current_.blocks[current_.entry.value].instructions)
        if (parameter_instruction(op)) for (auto def : op.defs)
            if (def.kind == machine::RegisterKind::Virtual) homes[def.id].reset();
    std::vector<bool> used(current_.stack_slots.size());
    for (const auto slot : homes) if (slot) used[slot->value] = true;
    native::color_home_slots(current_, current_, used, phi_instruction, false,
        [&](machine::Register reg) -> std::optional<std::size_t> {
            if (reg.kind != machine::RegisterKind::Virtual || !homes[reg.id]) return {};
            return homes[reg.id]->value;
        });
}

// A narrow test does not need the widened value. If only one arm
// uses it, defer the extension (and any spill) to that arm before
// coloring. Do this under pressure, where the saved live range pays
// for delaying an instruction until after the branch.
void MachineLowerer::sink_test_extensions() {
    std::optional<native::MachineLiveness> live;
    std::vector<bool> moved;
    for (auto& block : current_.blocks) {
        auto& code = block.instructions;
        if (block.successors.size() != 2 || code.size() < 2 ||
            code[code.size() - 2].opcode != Opcode::Zext) continue;
        auto& branch = code.back();
        if (branch.kind != machine::InstructionKind::ConditionalBranch || branch.patch ||
            (branch.condition_predicate != Opcode::TestEqImm &&
             branch.condition_predicate != Opcode::TestNeImm) || branch.uses.size() != 1) continue;
        auto* mask = std::get_if<machine::ImmediateOperand>(&branch.operands.back());
        if (!mask || mask->high) continue;
        if (!live) live = native::virtual_liveness(current_, phi_instruction);
        const auto& ranges = live->blocks[live->index(block.id)];
        unsigned demand = 0;
        ranges.out.each([&](std::size_t id) {
            if (current_.virtual_register_classes[id] == machine::VirtualRegisterClass::Integer)
                ++demand;
        });
        if (demand < ordinary_bank_colors[0]) continue;
        const auto a = block.successors[0], b = block.successors[1];
        if (a == block.id || b == block.id || a == b ||
            phi_instruction(current_.blocks[a.value].instructions.front()) ||
            phi_instruction(current_.blocks[b.value].instructions.front())) continue;
        auto first = code.size() - 1;
        while (first) {
            auto& op = code[first - 1];
            if (op.opcode != Opcode::Zext || op.patch || op.has_side_effects ||
                op.defs.size() != 1 || op.uses.size() != 1) break;
            const auto result = op.defs.front(), source = op.uses.front();
            if (result.kind != machine::RegisterKind::Virtual || source.kind != machine::RegisterKind::Virtual ||
                result.mode != machine::i32 || (source.mode != machine::i8 && source.mode != machine::i16)) break;
            const bool left = live->blocks[live->index(a)].in.contains(result.id);
            const bool right = live->blocks[live->index(b)].in.contains(result.id);
            if (left == right) break;
            auto& dest = current_.blocks[(left ? a : b).value];
            if (dest.predecessors.size() != 1 || dest.id == current_.entry) break;
            if (branch.uses.front() == result) {
                if (mask->value >> source.mode.bits) break;
                branch.uses.front() = source;
                branch.operands.front() = register_operand(source);
                mask->mode = source.mode;
            }
            // The old branch state may name this definition before
            // it now executes. Drop those locations on both paths.
            if (moved.empty()) moved.resize(current_.virtual_registers.size());
            moved[result.id] = true;
            op.debug_state = 0;
            dest.instructions.insert(dest.instructions.begin(), std::move(op));
            --first;
        }
        code.erase(code.begin() + static_cast<std::ptrdiff_t>(first), code.end() - 1);
    }
    if (!moved.empty()) native::discard_debug_values(current_, moved);
}

void MachineLowerer::allocate_values() {
    if (options_.machine_combine && options_.optimize_for == OptimizationGoal::Speed &&
        current_.labels.empty()) sink_test_extensions();
    auto candidates = loop_address_candidates();
    if (candidates.empty()) { color_registers(); return; }
    auto uncolored = current_;
    color_registers();
    std::erase_if(candidates, [&](const auto& c) { return assigned(c.address).has_value(); });
    if (candidates.empty()) return;

    // Price the short ranges with exactly the same scratch, edge and call
    // constraints as the original allocation. Keep a preheader definition
    // only when it is resident and does not displace a resident value.
    auto original = std::exchange(current_, std::move(uncolored));
    auto original_ranges = shared_gpr_ranges_;
    std::vector<std::pair<machine::BlockId, machine::Instruction>> entries;
    for (auto& c : candidates) {
        std::optional<machine::Register> local;
        for (const auto& [block, index] : c.readers) {
            auto& op = current_.blocks[block.value].instructions[index];
            if (std::ranges::find(op.uses, c.address) == op.uses.end()) continue;
            if (!local) local = integer_temporary(c.address.mode, c.recipe.location);
            std::ranges::replace(op.uses, c.address, *local);
            for (auto& operand : op.operands) {
                if (auto* reg = std::get_if<machine::RegisterOperand>(&operand); reg && reg->value == c.address)
                    reg->value = *local;
                if (auto* mem = std::get_if<machine::FrameAddressOperand>(&operand); mem && mem->base == c.address)
                    mem->base = *local;
            }
        }
        if (!local) continue;
        c.recipe.defs = {*local};
        c.recipe.debug_state = 0;
        c.recipe.debug_definition.reset();
        entries.emplace_back(c.preheader, std::move(c.recipe));
    }
    for (auto& [id, recipe] : entries) {
        auto& block = current_.blocks[id.value];
        block.instructions.insert(block.instructions.end() - 1, std::move(recipe));
    }
    color_registers();
    const auto& colors = current_.virtual_register_assignments;
    const auto& old = original.virtual_register_assignments;
    bool fits = current_.callee_saved_registers.size() <= original.callee_saved_registers.size();
    for (std::size_t i = 0; i < colors.size(); ++i)
        if (!colors[i] && (i >= old.size() || old[i])) fits = false;
    // Loop transfers can change instruction positions and add exit
    // blocks. Calls keep their order in the original blocks.
    for (const auto& block : original.blocks) {
        if (block.id.value >= current_.blocks.size()) continue;
        const auto& next = current_.blocks[block.id.value].instructions;
        auto at = next.begin();
        for (const auto& op : block.instructions) if (op.kind == machine::InstructionKind::Call) {
            while (at != next.end() && at->kind != machine::InstructionKind::Call) ++at;
            if (at == next.end() || at->live_across_call.size() > op.live_across_call.size()) fits = false;
            if (at != next.end()) ++at;
        }
    }
    if (!fits) {
        current_ = std::move(original);
        shared_gpr_ranges_ = std::move(original_ranges);
    }
}

// A qword AND mask may be encodable only by clearing the upper
// half of a register. A dword memory destination cannot do that.
bool MachineLowerer::immediate_home_update(const machine::Instruction& op) {
    if (op.patch || op.has_side_effects || op.defs.size() != 1 || op.uses.size() != 1 ||
        (op.opcode != Opcode::AddImm && op.opcode != Opcode::SubImm &&
         op.opcode != Opcode::AndImm && op.opcode != Opcode::OrImm && op.opcode != Opcode::XorImm))
        return false;
    const auto dest = op.defs.front(), src = op.uses.front();
    if (dest.kind != machine::RegisterKind::Virtual || src.kind != machine::RegisterKind::Virtual ||
        dest.mode != src.mode || (dest.mode != machine::i32 && dest.mode != machine::i64)) return false;
    const auto imm = std::get<machine::ImmediateOperand>(op.operands[1]);
    return dest.mode == machine::i32 || std::in_range<std::int32_t>(static_cast<std::int64_t>(imm.value));
}

void MachineLowerer::color_registers() {
    const auto count = current_.virtual_registers.size();
    if (count == 0) return;
    const auto& incoming = parameter_storage_;
    // A stack input may have disappeared into a packed arithmetic
    // operand. Reserve capture scratch only for remaining transfers.
    const bool capture_scratch = incoming.needs_capture_scratch &&
        (!explicit_entry_ ||
         std::ranges::none_of(hir_.function(current_.source).parameters,
                              [&](const auto& param) { return is_vector(hir_, param.type); }) ||
         std::ranges::any_of(current_.blocks, [&](const auto& block) {
            return std::ranges::any_of(block.instructions, [&](const auto& op) {
                if (!parameter_instruction(op) || op.kind == machine::InstructionKind::Copy) return false;
                const auto index = parameter_index(op);
                return index >= incoming.scratch_free_capture.size() || !incoming.scratch_free_capture[index];
            });
        }));
    using Reservation = machine::RegisterReservation;
    using Scope = Reservation::Scope;
    const auto reserve = [](machine::Instruction& instruction, machine::PhysicalRegisterId unit,
                            std::initializer_list<Scope> scopes,
                            std::optional<machine::VirtualRegisterId> exempt = {}) {
        for (const auto scope : scopes) instruction.register_reservations.push_back({unit, scope, exempt});
    };
    const unsigned native_vector_bits =
        subtarget_.has_feature(Feature::Avx512f) ? 512U :
        subtarget_.has_feature(Feature::Avx2) ? 256U : 128U;
    const unsigned allocatable_vector_bits = std::min(native_vector_bits, preferred_vector_width(options_));
    const auto homes = native::required_allocation_homes(current_);
    std::vector<bool> eligible(count);
    for (std::size_t id = 0; id < count; ++id) {
        const auto cls = current_.virtual_register_classes[id];
        eligible[id] = !homes.contains(id) && cls != machine::VirtualRegisterClass::Memory &&
            (cls != machine::VirtualRegisterClass::Vector ||
             current_.virtual_registers[id].bits <= allocatable_vector_bits);
    }
    std::vector<std::pair<std::uint32_t, std::uint16_t>> parameter_definitions;
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            const bool parameter =
                instruction.source_parameter ||
                instruction.opcode == Opcode::Parameter ||
                instruction.opcode == Opcode::Fparameter ||
                instruction.opcode == Opcode::Vparameter ||
                instruction.opcode == Opcode::AggregateParameter;
            if (parameter) {
                const auto parameter_index = MachineLowerer::parameter_index(instruction);
                // Captures can share their own endpoint. The incoming
                // arguments occupy every other endpoint simultaneously.
                auto own_endpoint = parameter_index < incoming.direct.size()
                    ? incoming.direct[parameter_index] : std::nullopt;
                // A record has no single endpoint. Each piece capture
                // already names the exact register it reads.
                if (instruction.parameter_byte_offset &&
                    instruction.kind == machine::InstructionKind::Copy &&
                    instruction.uses.front().kind == machine::RegisterKind::Physical &&
                    canonical_storage_view({instruction.uses.front().id})->register_class == RegisterClass::simd)
                    own_endpoint = static_cast<std::uint16_t>(instruction.uses.front().id);
                for (const auto endpoint : incoming.used)
                    if (own_endpoint != endpoint) reserve(instruction, {endpoint}, {Scope::Defs});
                if (capture_scratch) {
                    for (const auto name : {"rax", "rdx", "r10", "xmm0"})
                        if (const auto* view = find_register_view(name))
                            reserve(instruction, {temps_.unit(view->storage_id)}, {Scope::Defs});
                }
                for (const auto reg : instruction.defs)
                    if (reg.kind == machine::RegisterKind::Virtual && own_endpoint)
                        parameter_definitions.emplace_back(reg.id, *own_endpoint);
            }
        }
    }

    const auto is_phi = [](const machine::Instruction& instruction) {
        return instruction.opcode == Opcode::Phi ||
               instruction.opcode == Opcode::Fphi ||
               instruction.opcode == Opcode::Vphi;
    };
    const auto* rax = find_register_view("rax");
    const auto* rcx = find_register_view("rcx");
    const auto* rdx = find_register_view("rdx");
    const auto* r8 = canonical_storage_view({temps_.unit(find_register_view("r8")->storage_id)});
    const auto* r9 = canonical_storage_view({temps_.unit(find_register_view("r9")->storage_id)});
    const auto* r10 = canonical_storage_view({temps_.unit(find_register_view("r10")->storage_id)});
    const auto* r11 = canonical_storage_view({temps_.unit(find_register_view("r11")->storage_id)});
    // scalar_access uses only RAX for an unassigned floating
    // pointer. Data stages in XMM0 or on the x87 stack, even when
    // both operands have homes.
    const auto floating_pointer = [](const machine::Instruction& instruction) {
        // Both scalar and packed pointer transfers stage a home
        // address through RAX. Only indexed addressing needs RCX.
        return instruction.opcode == Opcode::FpointerLoad || instruction.opcode == Opcode::FpointerStore ||
               instruction.opcode == Opcode::VpointerLoad || instruction.opcode == Opcode::VpointerStore;
    };
    // The packed shift expansion uses SIMD registers even when
    // its vectors have homes. Keep the GPR reservations for scalar
    // lane expansion and for folded addresses.
    const auto packed_shift = [&](const machine::Instruction& instruction) {
        const auto op = instruction.opcode;
        if ((op != Opcode::Vshl && op != Opcode::VshrS && op != Opcode::VshrU) ||
            instruction.may_load || instruction.defs.size() != 1) return false;
        return integer_operation_width(subtarget_, options_, instruction, vector_shape(instruction)) != 0;
    };
    const auto safe_without_extra_integer_scratch =
        [&](const machine::Instruction& instruction) {
            if (instruction.kind != machine::InstructionKind::Target) {
                return true;
            }
            const auto& opcode = instruction.opcode;
            if (floating_pointer(instruction) || packed_shift(instruction) ||
                opcode == Opcode::ScalarMove || opcode == Opcode::ExtractField || fixed_arithmetic(opcode) ||
                !three_operand_shift(opcode).empty()) return true;
            const auto base = binary_base_opcode(opcode);
            const auto scalar_simd = [&] {
                return std::none_of(
                           instruction.defs.begin(),
                           instruction.defs.end(),
                           [](const auto& reg) {
                               return reg.mode.bits > 64;
                           }) &&
                       std::none_of(
                           instruction.uses.begin(),
                           instruction.uses.end(),
                           [](const auto& reg) {
                               return reg.mode.bits > 64;
                           });
            };
            const auto floating_vector = [&] {
                for (auto operand = instruction.operands.rbegin();
                     operand != instruction.operands.rend(); ++operand) {
                    if (const auto* metadata =
                            std::get_if<machine::ImmediateOperand>(
                                &*operand)) {
                        return (metadata->high & (1ULL << 32U)) != 0;
                    }
                }
                return false;
            };
            if ((opcode == Opcode::Fparameter ||
                 opcode == Opcode::Fconstant ||
                 opcode == Opcode::Fphi ||
                 opcode == Opcode::FindexedLoad ||
                 opcode == Opcode::FindexedStore ||
                 opcode == Opcode::FglobalLoad ||
                 opcode == Opcode::FglobalStore ||
                 !scalar_float_arithmetic(base).empty()) &&
                scalar_simd()) {
                // Ordinary f32/f64 paths use SIMD and, when needed,
                // RAX/RCX. A global access declares its address scratch.
                return true;
            }
            if (opcode == Opcode::Vphi ||
                opcode == Opcode::VsignMask ||
                opcode == Opcode::Vsplat ||
                opcode == Opcode::VsplatConstant ||
                opcode == Opcode::Vconstant ||
                opcode == Opcode::Vxor ||
                opcode == Opcode::VindexedLoad ||
                opcode == Opcode::VindexedStore ||
                opcode == Opcode::VpointerLoad ||
                opcode == Opcode::VpointerStore || opcode == Opcode::VmaskedStore ||
                opcode == Opcode::VinsertIndexed || opcode == Opcode::VinsertPointer ||
                opcode == Opcode::VbroadcastIndexed ||
                opcode == Opcode::VbroadcastPointer ||
                opcode == Opcode::VlaneStoreIndexed ||
                opcode == Opcode::VlaneStorePointer ||
                opcode == Opcode::Vload || opcode == Opcode::Vstore ||
                has_property(opcode, OpcodeProperty::Reduction) ||
                opcode == Opcode::Vextract) {
                return true;
            }
            if (opcode == Opcode::Vadd || opcode == Opcode::Vsub ||
                opcode == Opcode::Vmul || opcode == Opcode::Vdiv ||
                opcode == Opcode::Vsdiv) {
                // Packed floating arithmetic never enters the scalar
                // integer fallback that reserves R10/R11.
                if (floating_vector()) return true;
                if (opcode == Opcode::Vmul &&
                    subtarget_.has_feature(Feature::Avx2)) {
                    for (auto operand = instruction.operands.rbegin();
                         operand != instruction.operands.rend();
                         ++operand) {
                        if (const auto* metadata =
                                std::get_if<machine::ImmediateOperand>(
                                    &*operand)) {
                            return metadata->value == 64;
                        }
                    }
                }
                return false;
            }
            if (opcode == Opcode::Parameter ||
                opcode == Opcode::Constant ||
                opcode == Opcode::ScalarClearFloat ||
                opcode == Opcode::Patch ||
                opcode == Opcode::Expect ||
                opcode == Opcode::Select ||
                opcode == Opcode::IntrinsicNoop ||
                opcode == Opcode::Phi ||
                opcode == Opcode::LifetimeStart ||
                opcode == Opcode::LifetimeEnd ||
                opcode == Opcode::Load || opcode == Opcode::Store ||
                // A scalar pointer load stages a spilled address or
                // result in the accumulator, even when both spill. A
                // store declares its scratches as effects of its homes.
                opcode == Opcode::PointerLoad || opcode == Opcode::PointerStore ||
                opcode == Opcode::IndexedLoad ||
                opcode == Opcode::ZextLoad || opcode == Opcode::SextLoad ||
                opcode == Opcode::GlobalLoad ||
                opcode == Opcode::GlobalStore ||
                opcode == Opcode::LabelAddress ||
                opcode == Opcode::StackAddress ||
                opcode == Opcode::GlobalAddress ||
                opcode == Opcode::IndexedAddress ||
                opcode == Opcode::Neg || opcode == Opcode::Not || opcode == Opcode::Bswap ||
                opcode == Opcode::Iszero || opcode == Opcode::Sext ||
                opcode == Opcode::Zext || opcode == Opcode::Trunc ||
                opcode == Opcode::Reinterpret || base == Opcode::Add ||
                base == Opcode::Sub || base == Opcode::Mul ||
                base == Opcode::And || base == Opcode::Or ||
                base == Opcode::Xor || base == Opcode::Shl ||
                base == Opcode::ShrS || base == Opcode::ShrU ||
                base == Opcode::Rotl || base == Opcode::Rotr ||
                has_property(base, OpcodeProperty::Comparison) ||
                !flags_condition(opcode).empty()) {
                return std::none_of(
                    instruction.defs.begin(), instruction.defs.end(),
                    [](const auto& reg) { return reg.mode.bits > 64; }) &&
                       std::none_of(
                           instruction.uses.begin(), instruction.uses.end(),
                           [](const auto& reg) { return reg.mode.bits > 64; });
            }
            return false;
        };
    const auto has_operand_of_class =
        [&](const machine::Instruction& instruction,
            machine::VirtualRegisterClass value_class) {
            const auto matches = [&](const machine::Register& reg) {
                return reg.kind == machine::RegisterKind::Virtual &&
                       reg.id < count &&
                       current_.virtual_register_classes[reg.id] ==
                           value_class;
            };
            return std::any_of(instruction.uses.begin(),
                               instruction.uses.end(), matches) ||
                   std::any_of(instruction.defs.begin(),
                               instruction.defs.end(), matches);
        };
    // These expansions write RAX/RCX only to stage a home-resident
    // operand or result.
    const auto simd_scratch = [&](const char* name) {
        return machine::PhysicalRegisterId{temps_.unit(find_register_view(name)->storage_id)};
    };
    const std::array scratches{simd_scratch("xmm0"), simd_scratch("xmm1"), simd_scratch("xmm2")};
    // These clobbers describe staging only. A selected register
    // operand or result avoids the fixed scratch altogether.
    const auto home_only_simd = [](const machine::Instruction& op) {
        using O = Opcode;
        const auto code = op.kind == machine::InstructionKind::ConditionalBranch
            ? op.condition_predicate : op.opcode;
        if (code == O::Sitofp || code == O::Fptosi || code == O::Uitofp || code == O::Fptoui) {
            const auto from = op.uses.front().mode.bits;
            const auto to = op.defs.front().mode.bits;
            return from <= 64 && to <= 64 && !(code == O::Uitofp && from == 64) &&
                !(code == O::Fptoui && to == 64);
        }
        return code == O::FrameLoad || code == O::FrameStore ||
            code == O::FindexedLoad || code == O::FindexedStore ||
            code == O::FpointerLoad || code == O::FpointerStore ||
            code == O::Fload || code == O::Fstore ||
            code == O::FglobalLoad || code == O::FglobalStore ||
            code == O::VpointerLoad || code == O::VpointerStore || code == O::VmaskedStore ||
            code == O::VindexedLoad || code == O::VindexedStore ||
            code == O::FcmpLt || code == O::FcmpGt || code == O::FcmpLe ||
            code == O::FcmpGe || code == O::FcmpEq || code == O::FcmpNe;
    };
    const auto folded_compare = [](const machine::Instruction& instruction) {
        const auto opcode = instruction.kind ==
                machine::InstructionKind::ConditionalBranch
            ? instruction.condition_predicate : instruction.opcode;
        return has_property(opcode, OpcodeProperty::Memory) &&
               has_property(opcode, OpcodeProperty::Comparison) &&
               !has_property(opcode, OpcodeProperty::Floating) &&
               !has_property(opcode, OpcodeProperty::Vector);
    };
    const auto leaf_scratch_free =
        [&](const machine::Instruction& instruction) {
            if (floating_pointer(instruction) || packed_shift(instruction) || low_vector_view(instruction))
                return true;
            if (has_operand_of_class(
                    instruction, machine::VirtualRegisterClass::Memory)) {
                return false;
            }
            if (instruction.kind != machine::InstructionKind::Target) {
                if (instruction.kind == machine::InstructionKind::Call) {
                    if (!instruction.direct_callee) return false;
                    const auto* dynamic =
                        dynamic_plans_.find(*instruction.direct_callee);
                    if (!dynamic ||
                        dynamic->call.outgoing_area_size != 0 ||
                        instruction.call_argument_types.size() + 1U !=
                            instruction.operands.size()) {
                        return false;
                    }
                    for (std::size_t index = 0;
                         index < instruction.call_argument_types.size();
                         ++index) {
                        const auto type =
                            instruction.call_argument_types[index];
                        if (is_aggregate(hir_, type) ||
                            is_vector(hir_, type) ||
                            is_floating(hir_, type) ||
                            type_bits(hir_, type) > 64 ||
                            !std::holds_alternative<
                                machine::RegisterOperand>(
                                instruction.operands[index + 1U])) {
                            return false;
                        }
                    }
                    // Direct scalar dynamic calls express their integer
                    // clobbers and endpoint copies explicitly; their
                    // only cycle scratch is XMM2.
                    return true;
                }
                const bool jump_table =
                    instruction.kind ==
                        machine::InstructionKind::IndirectBranch &&
                    instruction.operands.size() >= 2 &&
                    std::holds_alternative<machine::ImmediateOperand>(
                        instruction.operands[1]);
                return instruction.kind !=
                           machine::InstructionKind::IndirectBranch ||
                       jump_table;
            }
            const auto base = binary_base_opcode(instruction.opcode);
            if (instruction.opcode == Opcode::ScalarMove ||
                fixed_arithmetic(instruction.opcode) ||
                !three_operand_shift(instruction.opcode).empty()) return true;
            if (instruction.opcode == Opcode::Parameter ||
                instruction.opcode == Opcode::Constant ||
                instruction.opcode == Opcode::ScalarClearFloat ||
                instruction.opcode == Opcode::Fconstant ||
                !flags_condition(instruction.opcode).empty() ||
                instruction.opcode == Opcode::Fphi ||
                instruction.opcode == Opcode::FindexedLoad ||
                !scalar_float_arithmetic(base).empty() ||
                instruction.opcode == Opcode::Expect ||
                instruction.opcode == Opcode::Select ||
                instruction.opcode == Opcode::IntrinsicNoop ||
                instruction.opcode == Opcode::Phi ||
                instruction.opcode == Opcode::LifetimeStart ||
                instruction.opcode == Opcode::LifetimeEnd ||
                instruction.opcode == Opcode::IndexedLoad ||
                instruction.opcode == Opcode::ZextLoad ||
                instruction.opcode == Opcode::SextLoad ||
                instruction.opcode == Opcode::IndexedStore ||
                instruction.opcode == Opcode::FindexedStore ||
                base == Opcode::Add || base == Opcode::Sub ||
                base == Opcode::Mul || base == Opcode::And ||
                base == Opcode::Or || base == Opcode::Xor ||
                base == Opcode::Shl || base == Opcode::ShrS ||
                base == Opcode::ShrU || base == Opcode::Rotl ||
                base == Opcode::Rotr ||
                ((has_property(base, OpcodeProperty::Comparison) ||
                  has_property(base, OpcodeProperty::Test)) &&
                 !has_property(base, OpcodeProperty::Vector)) ||
                instruction.opcode == Opcode::Vphi ||
                instruction.opcode == Opcode::VsignMask ||
                instruction.opcode == Opcode::Vsplat ||
                instruction.opcode == Opcode::Vconstant ||
                instruction.opcode == Opcode::VpermuteLanes ||
                instruction.opcode == Opcode::VindexedLoad ||
                instruction.opcode == Opcode::VindexedStore ||
                instruction.opcode == Opcode::VinsertIndexed ||
                instruction.opcode == Opcode::VbroadcastIndexed ||
                instruction.opcode == Opcode::VlaneStoreIndexed ||
                instruction.opcode == Opcode::Vload ||
                instruction.opcode == Opcode::Vstore ||
                has_property(instruction.opcode,
                             OpcodeProperty::Reduction)) {
                return true;
            }
            const machine::ImmediateOperand* shape = nullptr;
            for (auto operand = instruction.operands.rbegin();
                 !shape && operand != instruction.operands.rend();
                 ++operand) {
                shape = std::get_if<machine::ImmediateOperand>(&*operand);
            }
            // A 512-bit comparison forms its mask from RAX, and so does
            // the sign bias of an unsigned one.
            if (has_property(base, OpcodeProperty::Comparison) &&
                (instruction.uses.empty() ||
                 instruction.uses.front().mode.bits > 256 ||
                 base == Opcode::VcmpUlt || base == Opcode::VcmpUle ||
                 base == Opcode::VcmpUgt || base == Opcode::VcmpUge)) {
                return false;
            }
            // An integer operation without a packed form is expanded lane
            // by lane through RAX and RCX.
            if (instruction.opcode == Opcode::Vadd ||
                instruction.opcode == Opcode::Vsub ||
                instruction.opcode == Opcode::Vxor ||
                instruction.opcode == Opcode::Vmul ||
                instruction.opcode == Opcode::VmulImm ||
                instruction.opcode == Opcode::Vsdiv ||
                has_property(base, OpcodeProperty::Comparison)) {
                return shape && ((shape->high & (1ULL << 32U)) != 0 ||
                                 packed_integer_operation_supported(
                                     subtarget_, instruction.opcode,
                                     static_cast<unsigned>(shape->value),
                                     128, false));
            }
            // A variable lane is read through RCX into RAX and written
            // through both. A byte without PINSRB declares them.
            if (instruction.opcode == Opcode::Vextract ||
                (instruction.opcode == Opcode::Vinsert && instruction.defs.front().mode.bits == 128)) {
                return instruction.operands.size() >= 2 &&
                       std::holds_alternative<machine::ImmediateOperand>(
                           instruction.operands[1]);
            }
            // A nonzero integer splat is formed in RAX.
            if (instruction.opcode == Opcode::VsplatConstant &&
                !instruction.operands.empty()) {
                const auto* constant =
                    std::get_if<machine::ImmediateOperand>(
                        &instruction.operands.front());
                return shape && (shape->high & (1ULL << 32U)) == 0 &&
                       constant && constant->value == 0 &&
                       constant->high == 0;
            }
            return false;
        };
    std::vector<machine::Instruction*> deferred_compare_scratch;
    std::vector<machine::Instruction*> deferred_store_scratch;
    const auto stages_integer = [&](machine::Register reg) {
        return reg.kind == machine::RegisterKind::Virtual &&
            current_.virtual_register_classes[reg.id] == machine::VirtualRegisterClass::Integer;
    };
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            auto* item = &instruction;
            const bool phi = is_phi(*item);
            const bool declared = leaf_scratch_free(*item);
            const bool memory_class = has_operand_of_class(*item, machine::VirtualRegisterClass::Memory);
            const bool conditional = declared ||
                (item->kind == machine::InstructionKind::Target && !memory_class &&
                 ((item->opcode == Opcode::Reinterpret && !has_operand_of_class(
                      *item, machine::VirtualRegisterClass::Floating)) ||
                  item->opcode == Opcode::Load || item->opcode == Opcode::Store ||
                  item->opcode == Opcode::IncomingLoad ||
                    item->opcode == Opcode::OutgoingStore ||
                    item->opcode == Opcode::PrepareCall ||
                    item->opcode == Opcode::Zext ||
                    item->opcode == Opcode::Sext ||
                    item->opcode == Opcode::Trunc ||
                    item->opcode == Opcode::Neg ||
                    item->opcode == Opcode::ExtractField ||
                    (item->opcode == Opcode::Bswap && item->defs.front().mode.bits <= 64) ||
                    item->opcode == Opcode::Not ||
                    item->opcode == Opcode::Iszero ||
                    item->opcode == Opcode::StackAddress ||
                    item->opcode == Opcode::LabelAddress ||
                    item->opcode == Opcode::GlobalAddress ||
                    item->opcode == Opcode::IndexedAddress ||
                    item->opcode == Opcode::PointerLoad ||
                    item->opcode == Opcode::PointerStore ||
                    item->opcode == Opcode::VinsertPointer ||
                    item->opcode == Opcode::VbroadcastPointer ||
                    item->opcode == Opcode::VlaneStorePointer ||
                    item->opcode == Opcode::GlobalLoad ||
                    item->opcode == Opcode::GlobalStore ||
                    item->opcode == Opcode::FglobalLoad ||
                    item->opcode == Opcode::FglobalStore));
            bool wide_form = false;
            for (const auto* regs : {&item->defs, &item->uses}) {
                if (std::ranges::any_of(*regs, [](auto reg) { return reg.mode.bits > 64; })) {
                    wide_form = true;
                    break;
                }
            }
            // A selected fixed operand or call endpoint is already in
            // the allocation problem. Legacy expansions that can still
            // write RDX implicitly reserve it over their own operands.
            if (rdx && !declared &&
                (memory_class || wide_form || item->kind == machine::InstructionKind::Call ||
                 item->kind == machine::InstructionKind::IndirectBranch ||
                 has_property(item->opcode, OpcodeProperty::Atomic) ||
                 has_property(item->opcode, OpcodeProperty::Stack) ||
                 has_property(item->opcode, OpcodeProperty::Aggregate) ||
                 has_property(item->opcode, OpcodeProperty::Variadic))) {
                reserve(*item, {rdx->storage_id}, {Scope::Across, Scope::Uses, Scope::Defs});
                if (phi) reserve(*item, {rdx->storage_id}, {Scope::PhiUses, Scope::PhiDefs});
            }
            if (rax && rcx && conditional && !phi && item->kind != machine::InstructionKind::Call &&
                item->opcode != Opcode::ScalarMove && !fixed_register_copy(*item)) {
                machine::HomeRegisterEffect effect{{{rax->storage_id}, {rcx->storage_id}}, {}};
                // A scalar ALU reads a home as a memory source or into
                // its destination. An uncolored destination uses RAX.
                // Only a variable shift or folded address needs RCX.
                const auto base = x86_64::base_opcode(item->opcode);
                const bool immediate = has_property(item->opcode, OpcodeProperty::Immediate);
                if (floating_pointer(*item)) {
                    effect.units = {{rax->storage_id}};
                } else if (!wide_form && item->kind == machine::InstructionKind::Target &&
                    (item->opcode == Opcode::Constant || item->opcode == Opcode::ExtractField || item->opcode == Opcode::Neg ||
                     item->opcode == Opcode::Not || item->opcode == Opcode::Bswap ||
                     item->opcode == Opcode::Load || item->opcode == Opcode::Store ||
                     item->opcode == Opcode::PointerLoad ||
                     (!has_property(item->opcode, OpcodeProperty::Memory) &&
                      !scalar_arithmetic(base).empty() &&
                      (base != Opcode::Mul || item->defs.front().mode.bits >= 16)) ||
                     (immediate && !variable_shift(base).empty()))) {
                    effect.units = {{rax->storage_id}};
                }
                const bool capture = item->opcode == Opcode::Parameter && !item->operands.empty() &&
                    [&] {
                        const auto index = std::get<machine::ImmediateOperand>(item->operands.front()).value;
                        return index >= incoming.scratch_free_capture.size() || !incoming.scratch_free_capture[index];
                    }();
                if (!capture) {
                    // An indexed store reloads the stored value separately, through R10.
                    auto uses = std::span(item->uses);
                    if (item->opcode == Opcode::IndexedStore && uses.size() == 3) uses = uses.first(2);
                    for (const auto operands : {uses, std::span(item->defs)})
                        for (const auto reg : operands)
                            if (stages_integer(reg)) effect.when_unassigned.push_back({reg.id});
                }
                if (capture || !effect.when_unassigned.empty())
                    item->home_register_effects.push_back(std::move(effect));
            }
            if (rax && rcx && rdx && folded_compare(*item) && stages_integer(item->uses.front())) {
                item->home_register_effects.push_back({{{rdx->storage_id}}, {{item->uses.front().id}}});
                if (item->kind == machine::InstructionKind::ConditionalBranch) {
                    const auto scratch = machine::Register::physical_register({rdx->storage_id}, machine::i64);
                    if (std::erase(item->clobbers, scratch)) deferred_compare_scratch.push_back(item);
                }
            }
            // A spilled address moves to R10 when the stored value is in RAX.
            if (r10 && !wide_form && item->opcode == Opcode::PointerStore && stages_integer(item->uses.front()))
                item->home_register_effects.push_back({{{r10->storage_id}}, {{item->uses.front().id}}});
            // Scalar indexed stores stage only a spilled data operand
            // through R10. The second scratch is for the high word.
            bool scalar_store = false;
            if (r10 && !wide_form && item->opcode == Opcode::IndexedStore &&
                item->uses.size() == 3 && stages_integer(item->uses.back())) {
                const auto scratch = machine::Register::physical_register({r10->storage_id}, machine::i64);
                if (std::erase(item->clobbers, scratch)) {
                    scalar_store = true;
                    item->home_register_effects.push_back({{{r10->storage_id}}, {{item->uses.back().id}}});
                    deferred_store_scratch.push_back(item);
                }
            }
            if (!conditional && rax && rcx) {
                for (const auto* scratch : {rax, rcx}) {
                    reserve(*item, {scratch->storage_id}, {Scope::Across, Scope::Uses});
                    if (phi) reserve(*item, {scratch->storage_id}, {Scope::PhiDefs});
                }
            }
            if (!scalar_store && !safe_without_extra_integer_scratch(*item)) {
                if (wide_form && r8 && r9) {
                    for (const auto* scratch : {r8, r9})
                        reserve(*item, {scratch->storage_id}, {Scope::Across});
                }
                if (r10 && r11) {
                    for (const auto* scratch : {r10, r11})
                        reserve(*item, {scratch->storage_id}, {Scope::Across, Scope::Uses, Scope::Defs});
                }
            }
            if (item->kind == machine::InstructionKind::Call &&
                item->direct_callee && !item->fixed_arguments) {
                // Callee clobbers describe what survives the transfer;
                // argument endpoints additionally describe registers
                // overwritten while forming that transfer. A live value
                // may remain in an endpoint only when it is itself the
                // corresponding argument, in which case the parallel-copy
                // emitter preserves the no-op placement.
                if (const auto* dynamic =
                        dynamic_plans_.find(*item->direct_callee)) {
                    const auto argument_count = std::min(
                        dynamic->call.arguments.size(),
                        item->call_argument_types.size());
                    for (std::size_t index = 0;
                         index < argument_count; ++index) {
                        const auto& assignment =
                            dynamic->call.arguments[index];
                        if (assignment.indirect ||
                            assignment.pieces.size() != 1 ||
                            assignment.pieces.front().location.kind !=
                                LocationKind::Register ||
                            index + 1U >= item->operands.size()) {
                            continue;
                        }
                        const auto* source =
                            std::get_if<machine::RegisterOperand>(
                                &item->operands[index + 1U]);
                        const auto* endpoint = find_register_view(
                            assignment.pieces.front().location.reg);
                        if (!source || !endpoint) continue;
                        const auto exempt = source->value.kind == machine::RegisterKind::Virtual
                            ? std::optional(machine::VirtualRegisterId{source->value.id}) : std::nullopt;
                        reserve(*item, {endpoint->storage_id}, {Scope::Across}, exempt);
                    }
                }
            }
            if (item->kind != machine::InstructionKind::Call) {
                for (const auto& clobber : item->clobbers) {
                    if (clobber.kind != machine::RegisterKind::Physical) continue;
                    // A folded comparison uses RDX only when an operand is in its home.
                    if (rdx && clobber.id == rdx->storage_id && folded_compare(*item)) continue;
                    if ((clobber.id == scratches[0].value || clobber.id == scratches[1].value) &&
                        home_only_simd(*item)) continue;
                    reserve(*item, {clobber.id}, {Scope::Across, Scope::Uses, Scope::Defs});
                }
            }
        }
    }

    const auto& entity = hir_.function(current_.source);
    const auto* function_abi = abi_model(entity.abi);
    if (!function_abi) return;
    const auto* dynamic_function_plan =
        dynamic_plans_.find(current_.source);
    std::vector<std::optional<machine::PhysicalRegisterId>>
        parameter_endpoints(count);
    std::vector<std::optional<machine::PhysicalRegisterId>>
        direct_return_endpoints(count);
    std::vector<std::optional<machine::PhysicalRegisterId>>
        fixed_result_endpoints(count);
    std::vector<std::optional<machine::PhysicalRegisterId>>
        fixed_argument_endpoints(count);
    std::vector<bool> fixed_argument_endpoint_conflict(count);
    if (rax && rdx) {
        for (const auto& block : current_.blocks) {
            for (const auto& instruction : block.instructions) {
                if (fixed_register_copy(instruction) &&
                    instruction.uses.front().kind == machine::RegisterKind::Virtual) {
                    const auto id = instruction.uses.front().id;
                    const machine::PhysicalRegisterId endpoint{instruction.defs.front().id};
                    if (fixed_argument_endpoints[id] &&
                        *fixed_argument_endpoints[id] != endpoint) {
                        fixed_argument_endpoints[id].reset();
                        fixed_argument_endpoint_conflict[id] = true;
                    } else if (!fixed_argument_endpoint_conflict[id]) {
                        fixed_argument_endpoints[id] = endpoint;
                    }
                }
                if (instruction.kind == machine::InstructionKind::Copy &&
                    !instruction.source_parameter &&
                    instruction.uses.front().kind == machine::RegisterKind::Physical &&
                    instruction.defs.front().kind == machine::RegisterKind::Virtual) {
                    const auto id = instruction.defs.front().id;
                    const machine::PhysicalRegisterId endpoint{instruction.uses.front().id};
                    const bool simd = canonical_storage_view(endpoint)->register_class ==
                        RegisterClass::simd;
                    if (simd == (current_.virtual_register_classes[id] ==
                                 machine::VirtualRegisterClass::Floating)) {
                        fixed_result_endpoints[id] = endpoint;
                    }
                }
                if (instruction.kind ==
                        machine::InstructionKind::Call &&
                    instruction.direct_callee) {
                    const auto& callee = hir_.function(
                        *instruction.direct_callee);
                    if (const auto* dynamic =
                            dynamic_plans_.find(callee.id);
                        dynamic && !instruction.fixed_arguments) {
                        const auto argument_count = std::min(
                            dynamic->call.arguments.size(),
                            instruction.call_argument_types.size());
                        for (std::size_t index = 0;
                             index < argument_count; ++index) {
                            const auto& assignment =
                                dynamic->call.arguments[index];
                            if (assignment.indirect ||
                                assignment.value.transport !=
                                    ValueTransport::Direct ||
                                assignment.pieces.size() != 1 ||
                                assignment.pieces.front().location.kind !=
                                    LocationKind::Register ||
                                index + 1U >=
                                    instruction.operands.size()) {
                                continue;
                            }
                            const auto* source =
                                std::get_if<machine::RegisterOperand>(
                                    &instruction.operands[index + 1U]);
                            const auto* endpoint = find_register_view(
                                assignment.pieces.front().location.reg);
                            if (!source || !endpoint ||
                                source->value.kind !=
                                    machine::RegisterKind::Virtual ||
                                source->value.id >= count ||
                                endpoint->register_class !=
                                    RegisterClass::integer) {
                                continue;
                            }
                            const auto id = source->value.id;
                            const machine::PhysicalRegisterId color{
                                endpoint->storage_id};
                            if (fixed_argument_endpoint_conflict[id]) {
                                continue;
                            }
                            if (fixed_argument_endpoints[id] &&
                                *fixed_argument_endpoints[id] != color) {
                                fixed_argument_endpoints[id].reset();
                                fixed_argument_endpoint_conflict[id] =
                                    true;
                            } else {
                                fixed_argument_endpoints[id] = color;
                            }
                        }
                    }
                    if (instruction.defs.size() != 1 ||
                        instruction.defs.front().kind !=
                            machine::RegisterKind::Virtual) {
                        continue;
                    }
                    std::optional<ReturnAssignment> result;
                    if (const auto* dynamic =
                            dynamic_plans_.find(callee.id);
                        dynamic && dynamic->result) {
                        result = *dynamic->result;
                    } else if (!is_void(hir_, callee.result_type)) {
                        result = classify_function_result(
                            hir_, callee, subtarget_);
                    }
                    if (result && *result && !result->indirect &&
                        result->stack_size == 0 &&
                        result->pieces.size() == 1 &&
                        result->pieces.front().location.kind ==
                            LocationKind::Register &&
                        !is_floating(hir_, callee.result_type) &&
                        !is_vector(hir_, callee.result_type) &&
                        !is_aggregate(hir_, callee.result_type) &&
                        type_bits(hir_, callee.result_type) <= 64) {
                        if (const auto* endpoint = find_register_view(
                                result->pieces.front().location.reg);
                            endpoint &&
                            endpoint->register_class ==
                                RegisterClass::integer) {
                            fixed_result_endpoints[
                                instruction.defs.front().id] =
                                machine::PhysicalRegisterId{
                                    endpoint->storage_id};
                        }
                    }
                }
            }
        }
    }
    for (const auto [id, endpoint] : parameter_definitions)
        parameter_endpoints[id] = machine::PhysicalRegisterId{endpoint};
    // The narrow value of a received carrier prefers the register in
    // which the carrier arrives, where its truncation emits nothing.
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode != Opcode::Trunc ||
                instruction.defs.size() != 1 || instruction.uses.size() != 1 ||
                !promoted_.contains(instruction.defs.front().id)) {
                continue;
            }
            const auto narrow = instruction.defs.front().id;
            const auto carrier = instruction.uses.front().id;
            parameter_endpoints[narrow] = parameter_endpoints[carrier];
            fixed_result_endpoints[narrow] = fixed_result_endpoints[carrier];
        }
    }

    // A scalar produced immediately before a return can safely live in
    // the ABI result endpoint: its lifetime contains no later target
    // instruction that could use that endpoint as an implicit scratch.
    // Treat this as a physical affinity even for RAX/XMM0, which remain
    // unavailable as general-purpose colors until all implicit operand
    // constraints are represented in Machine IR.
    std::vector<unsigned> register_use_counts(count);
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < count) {
                    ++register_use_counts[use.id];
                }
            }
        }
    }
    std::optional<ReturnAssignment> function_result;
    if (!manual_plans_.find(current_.source)) {
        if (dynamic_function_plan && dynamic_function_plan->result) {
            function_result = *dynamic_function_plan->result;
        } else if (!is_void(hir_, entity.result_type)) {
            function_result = classify_function_result(
                hir_, entity, subtarget_);
        }
    }
    const RegisterView* direct_result_view{};
    bool direct_result_endpoint_reserved = false;
    if (function_result && *function_result &&
        !function_result->indirect &&
        function_result->stack_size == 0 &&
        function_result->pieces.size() == 1 &&
        function_result->pieces.front().location.kind ==
            LocationKind::Register) {
        direct_result_view = find_register_view(
            function_result->pieces.front().location.reg);
    }
    if (direct_result_view) {
        direct_result_endpoint_reserved = std::any_of(
            current_.stack_slots.begin(), current_.stack_slots.end(),
            [&](const machine::StackSlot& slot) {
                if (!slot.hard_register) return false;
                const auto* view =
                    machine_register_view(*slot.hard_register);
                return view && shares_register_storage(
                                   *view, *direct_result_view);
            });
        if (!direct_result_endpoint_reserved) {
            for (const auto& block : current_.blocks) {
                const auto reader = result_reader(block);
                if (!reader || *reader == 0) continue;
                const auto& producer = block.instructions[*reader - 1];
                if (producer.kind != machine::InstructionKind::Target ||
                    producer.opcode == Opcode::Phi ||
                    producer.opcode == Opcode::Fphi ||
                    producer.opcode == Opcode::Vphi ||
                    producer.defs.size() != 1) {
                    continue;
                }
                const auto value = block.instructions[*reader].uses.front();
                if (value.kind != machine::RegisterKind::Virtual ||
                    value.id >= count || producer.defs.front() != value ||
                    register_use_counts[value.id] != 1 ||
                    value.mode.bits == 0 || value.mode.bits > 64) {
                    continue;
                }
                const auto value_class =
                    current_.virtual_register_classes[value.id];
                const bool compatible =
                    (value_class ==
                         machine::VirtualRegisterClass::Integer &&
                     direct_result_view->register_class ==
                         RegisterClass::integer) ||
                    (value_class ==
                         machine::VirtualRegisterClass::Floating &&
                     direct_result_view->register_class ==
                         RegisterClass::simd);
                if (!compatible) continue;
                direct_return_endpoints[value.id] =
                    machine::PhysicalRegisterId{
                        direct_result_view->storage_id};
            }
        }
    }

    const auto function_may_clobber =
        [&](const RegisterView& candidate) {
            return current_function_may_clobber(candidate);
        };
    const auto is_simd_register = [&](machine::Register reg) {
        return reg.kind == machine::RegisterKind::Virtual &&
               reg.id < count &&
               (current_.virtual_register_classes[reg.id] ==
                    machine::VirtualRegisterClass::Floating ||
                current_.virtual_register_classes[reg.id] ==
                    machine::VirtualRegisterClass::Vector);
    };
    const bool emitter_may_form_fma =
        floating_contraction(options_) &&
        subtarget_.has_feature(Feature::Fma);
    // A home operand or result can make an otherwise register-only
    // operation stage through XMM0-XMM2. Use the same conditional
    // reservations as for GPRs. Fixed expansions still reserve their
    // scratches even when every operand has a color.
    const auto simd_register_form = [&](const machine::Instruction& op) {
        using O = Opcode;
        const auto code = op.opcode;
        if (op.kind == machine::InstructionKind::Copy || is_phi(op) || low_vector_view(op)) return true;
        if (emitter_may_form_fma && (code == O::Fadd || code == O::Fmul ||
                                     code == O::Vadd || code == O::Vmul)) return false;
        if (!scalar_float_arithmetic(binary_base_opcode(code)).empty() ||
            (code == O::IncomingLoad && vector_parameter(op)) ||
            ((code == O::OutgoingStore || code == O::IncomingStore) &&
             !op.uses.empty() && op.uses.front().mode.bits >= 128) ||
            code == O::Fparameter || code == O::Fconstant ||
            code == O::FrecordLane || code == O::FrecordPack ||
            home_only_simd(op) ||
            code == O::Fneg || code == O::Fiszero || code == O::Fextend ||
            code == O::Ftruncate || code == O::Freinterpret ||
            code == O::Vload || code == O::Vstore || code == O::Vconstant ||
            code == O::Vadd || code == O::Vsub || code == O::Vsdiv || code == O::VshuffleSingles || code == O::VpermuteLanes ||
            code == O::Vand || code == O::Vor || code == O::Vxor ||
            code == O::VshuffleBytes || code == O::Vaverage || code == O::VsaturatingAdd || code == O::VabsDiff ||
            code == O::Vfraction || code == O::VsumBytes || code == O::Vsad || code == O::VcountBytes ||
            code == O::VdotPairs || code == O::VmulDwordsSigned || code == O::VmulDwordsUnsigned)
            return true;
        if (code == O::Vmul) {
            // Integer multiply may synthesize the product in fixed
            // registers even when the inputs themselves are resident.
            const auto* shape = op.operands.empty() ? nullptr :
                std::get_if<machine::ImmediateOperand>(&op.operands.back());
            return shape && ((shape->high & (1ULL << 32U)) ||
                (shape->value != 64 && subtarget_.has_feature(Feature::Avx2)));
        }
        if (code == O::Vsplat && op.defs.front().mode.bits == 128) return true;
        if ((code == O::Vshl || code == O::VshrS || code == O::VshrU) &&
            op.uses.size() == 1 && vector_shape(op).element_bits >= 16 && packed_shift(op)) return true;
        if ((code == O::Vneg || code == O::Vnot) && op.defs.front().mode.bits <= 256 &&
            options_.code_model != CodeModel::Large && options_.code_model != CodeModel::Medium &&
            (op.defs.front().mode.bits == 128 || (preferred_vector_width(options_) >= 256 &&
                subtarget_.has_feature(Feature::Avx2)))) return true;
        if (code == O::Vinsert && op.operands.size() > 1 &&
            std::holds_alternative<machine::ImmediateOperand>(op.operands[1])) return true;
        if (code == O::Vextract) {
            // XMM2 takes an upper part, and an integer lane to shift.
            const auto* lane = op.operands.size() >= 2
                ? std::get_if<machine::ImmediateOperand>(&op.operands[1]) : nullptr;
            const auto shape = vector_shape(op);
            return lane && lane->value < 128U / shape.element_bits;
        }
        if (!subtarget_.has_feature(Feature::Avx2)) return false;
        return code == O::VandNot || code == O::VsignMask || code == O::Vsplat ||
            code == O::VsplatConstant || code == O::Vbswap16 || code == O::Vbswap16Mask ||
            code == O::Vselect || code == O::VselectSign || has_property(code, OpcodeProperty::Reduction);
    };
    for (auto& block : current_.blocks) {
        for (auto& op : block.instructions) {
            if (op.kind == machine::InstructionKind::Call || op.kind == machine::InstructionKind::Return ||
                fixed_register_copy(op)) continue;
            const auto touches = [&](const auto& predicate) {
                return std::ranges::any_of(op.uses, predicate) || std::ranges::any_of(op.defs, predicate);
            };
            const bool fixed = has_property(op.opcode, OpcodeProperty::Aggregate) ||
                has_property(op.opcode, OpcodeProperty::Atomic) ||
                has_operand_of_class(op, machine::VirtualRegisterClass::Memory);
            if (!fixed && !touches(is_simd_register)) continue;
            const bool stage = fixed || !simd_register_form(op) || touches([&](auto reg) {
                return is_simd_register(reg) && (!eligible[reg.id] ||
                    (!is_phi(op) && is_rematerialized_zero_vector(current_, reg)));
            });
            if (!stage && !is_phi(op)) {
                // An uncached literal has no defining instruction.
                // A nonzero RHS can be read from the pool, so leaving
                // it there must not displace other cached literals.
                if (op.opcode == Opcode::Fconstant && !op.defs.empty() &&
                    rematerialized_immediate(current_, op.defs.front())) continue;
                std::optional<std::uint32_t> pooled;
                if (!scalar_float_arithmetic(op.opcode).empty() && op.uses.size() == 2 &&
                    double_literal_pool(options_)) {
                    auto lhs = op.uses[0], rhs = op.uses[1];
                    if ((op.opcode == Opcode::Fadd || op.opcode == Opcode::Fmul) &&
                        rematerialized_immediate(current_, lhs)) std::swap(lhs, rhs);
                    const auto* literal = rematerialized_immediate(current_, rhs);
                    if (literal && literal->value && !rematerialized_immediate(current_, lhs))
                        pooled = rhs.id;
                }
                machine::HomeRegisterEffect effect;
                effect.units.assign(scratches.begin(), scratches.end());
                for (const auto* operands : {&op.uses, &op.defs})
                    for (const auto reg : *operands)
                        if (is_simd_register(reg) && pooled != reg.id)
                            effect.when_unassigned.push_back({reg.id});
                op.home_register_effects.push_back(std::move(effect));
            }
            if (!stage) continue;
            const auto base = binary_base_opcode(op.opcode);
            const bool left_in_place = !emitter_may_form_fma &&
                op.kind == machine::InstructionKind::Target && !scalar_float_arithmetic(base).empty() &&
                !op.uses.empty() && op.uses.front().mode.bits <= 64;
            std::optional<machine::VirtualRegisterId> exempt;
            if (left_in_place && op.uses.front().kind == machine::RegisterKind::Virtual) {
                const auto id = op.uses.front().id;
                if (std::none_of(op.uses.begin() + 1, op.uses.end(), [&](auto reg) {
                    return reg.kind == machine::RegisterKind::Virtual && reg.id == id;
                })) exempt = machine::VirtualRegisterId{id};
            }
            // A packed expansion can write its result before it is done
            // with the scratches.
            const bool packed = has_property(op.opcode, OpcodeProperty::Vector);
            for (const auto unit : scratches) {
                reserve(op, unit, {Scope::Across});
                if (packed) reserve(op, unit, {Scope::Defs});
                reserve(op, unit, {Scope::Uses}, exempt);
                if (is_phi(op)) reserve(op, unit, {Scope::PhiUses, Scope::PhiDefs});
            }
        }
    }
    const auto reserved_color = [&](machine::PhysicalRegisterId color) {
        const auto* view = canonical_storage_view(color);
        return view && register_reserved(subtarget_.target(), options_,
                                         *abi_model(current_.abi), view->storage_name);
    };
    const auto collect_colors =
        [&](std::initializer_list<std::string_view> names,
            bool clobbered) {
            std::vector<machine::PhysicalRegisterId> result;
            for (const auto name : names) {
                const auto* view = find_register_view(name);
                if (view && !reserved_color({view->storage_id}) &&
                    function_may_clobber(*view) == clobbered &&
                    (!current_.frame.cfa_anchor_register ||
                     current_.frame.cfa_anchor_register->value !=
                         view->storage_id)) {
                    result.push_back({view->storage_id});
                }
            }
            return result;
        };
    auto integer_colors = collect_colors(ordinary_integer_names, true);
    auto floating_colors = collect_colors(
        {"xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8",
         "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14",
         "xmm15"}, true);
    // RAX and RCX are ordinary volatile colors. An instruction that may
    // write them implicitly keeps the values live across it, and its
    // operands, out of both (above); one that writes them only to stage
    // a home-resident value releases conflicting colors after coloring.
    {
        const auto extra = collect_colors({"rax", "rcx"}, true);
        if (options_.optimize_for == OptimizationGoal::Size ||
            options_.optimize_for == OptimizationGoal::MinimumSize) {
            // Legacy registers avoid the extra REX bits carried by
            // R8-R11. Prefer them when byte count is the objective.
            integer_colors.insert(integer_colors.begin(),
                                  extra.begin(), extra.end());
            if (rdx) {
                const machine::PhysicalRegisterId rdx_color{
                    rdx->storage_id};
                const auto found = std::find(integer_colors.begin(),
                                             integer_colors.end(),
                                             rdx_color);
                if (found != integer_colors.end()) {
                    const auto value = *found;
                    integer_colors.erase(found);
                    const auto position = std::min<std::size_t>(
                        2, integer_colors.size());
                    integer_colors.insert(
                        std::next(integer_colors.begin(),
                                  static_cast<std::ptrdiff_t>(position)),
                        value);
                }
            }
        } else {
            const auto first_preserved = std::find_if(
                integer_colors.begin(), integer_colors.end(),
                [&](machine::PhysicalRegisterId color) {
                    const auto* view = canonical_storage_view(color);
                    return view && !function_may_clobber(*view);
                });
            integer_colors.insert(first_preserved,
                                  extra.begin(), extra.end());
        }
    }
    {
        // Prefer established colors, then the low volatile registers
        // before the first preserved register on Windows.
        const auto extra = collect_colors({"xmm0", "xmm1", "xmm2"}, true);
        const auto first_preserved = std::find_if(
            floating_colors.begin(), floating_colors.end(),
            [&](machine::PhysicalRegisterId color) {
                const auto* view = canonical_storage_view(color);
                return view && !function_may_clobber(*view);
            });
        floating_colors.insert(first_preserved, extra.begin(), extra.end());
    }
    // A loop-carried result is commonly a phi rather than the final
    // producer immediately preceding `return`. Once the leaf audit has
    // admitted the ABI endpoint as an ordinary color, prefer that color
    // for every directly returned scalar. Phi-copy affinity propagates
    // the preference around the loop and removes a final move as well as
    // an otherwise unnecessary callee-saved accumulator.
    if (direct_result_view && !direct_result_endpoint_reserved) {
        const machine::PhysicalRegisterId endpoint{
            direct_result_view->storage_id};
        const bool integer_endpoint =
            direct_result_view->register_class == RegisterClass::integer &&
            std::find(integer_colors.begin(), integer_colors.end(),
                      endpoint) != integer_colors.end();
        const bool simd_endpoint =
            direct_result_view->register_class == RegisterClass::simd &&
            std::find(floating_colors.begin(), floating_colors.end(),
                      endpoint) != floating_colors.end();
        if (integer_endpoint || simd_endpoint) {
            for (const auto& block : current_.blocks) {
                const auto reader = result_reader(block);
                if (!reader) continue;
                const auto value = block.instructions[*reader].uses.front();
                if (value.kind != machine::RegisterKind::Virtual ||
                    value.id >= count || value.mode.bits == 0 ||
                    value.mode.bits > 64) {
                    continue;
                }
                const auto value_class =
                    current_.virtual_register_classes[value.id];
                if ((integer_endpoint &&
                     value_class ==
                         machine::VirtualRegisterClass::Integer) ||
                    (simd_endpoint &&
                     value_class ==
                         machine::VirtualRegisterClass::Floating)) {
                    direct_return_endpoints[value.id] = endpoint;
                }
            }
        }
    }
    std::erase_if(integer_colors, reserved_color);
    std::erase_if(floating_colors, reserved_color);
    auto preserved_integer_colors =
        options_.optimize_for == OptimizationGoal::Size ||
                options_.optimize_for == OptimizationGoal::MinimumSize
            ? collect_colors(
                  {"rbx", "rsi", "rdi", "rbp", "r12", "r13",
                   "r14", "r15"},
                  false)
            : collect_colors(
                  {"rbx", "r12", "r13", "r14", "r15", "rdi",
                   "rsi", "rbp"},
                  false);
    // finalize_frame() runs after coloring because spill homes affect the
    // final size.  Reserve RBP from the allocator using every condition
    // that can already prove a frame pointer will be required; otherwise
    // a dynamic-stack value can be colored to RBP and overwrite the fixed
    // frame anchor.  COFF is conservative because late spill coloring can
    // push a frame across its probing threshold.
    const bool dynamic_stack = has_dynamic_stack(current_);
    const bool realigned_stack = has_over_aligned_slot(current_) || outgoing_area_realigned();
    const bool reserve_frame_pointer = dynamic_stack || realigned_stack ||
        !options_.omit_frame_pointer || subtarget_.object_format() == ObjectFormat::Coff;
    if (reserve_frame_pointer) {
        if (const auto* rbp = find_register_view("rbp")) {
            std::erase_if(
                preserved_integer_colors,
                [&](machine::PhysicalRegisterId color) {
                    return color.value == rbp->storage_id;
                });
        }
    }
    const auto preserved_floating_colors = collect_colors(
        {"xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8",
         "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14",
         "xmm15"}, false);
    const Dominance dominance(
        current_.blocks.size(), current_.entry.value,
        [&](std::uint32_t block) -> const auto& { return current_.blocks[block].successors; },
        [&](std::uint32_t block) -> const auto& { return current_.blocks[block].predecessors; });
    std::vector<unsigned> block_loop_depth(current_.blocks.size());
    std::vector<std::unordered_set<std::uint32_t>> natural_loop_blocks(
        current_.blocks.size());
    for (const auto& latch : current_.blocks) {
        for (const auto successor : latch.successors) {
            if (!dominance.dominates(successor.value, latch.id.value)) {
                continue;
            }
            auto& members = natural_loop_blocks[successor.value];
            members.insert(successor.value);
            std::vector<machine::BlockId> pending{latch.id};
            while (!pending.empty()) {
                const auto block = pending.back();
                pending.pop_back();
                if (!members.insert(block.value).second ||
                    block == successor) {
                    continue;
                }
                for (const auto predecessor :
                     current_.blocks[block.value].predecessors) {
                    pending.push_back(predecessor);
                }
            }
        }
    }
    for (const auto& members : natural_loop_blocks) {
        for (const auto block : members) {
            ++block_loop_depth[block];
        }
    }
    const auto returns = std::count_if(
        current_.blocks.begin(), current_.blocks.end(),
        [](const machine::Block& block) {
            return !block.instructions.empty() &&
                   block.instructions.back().kind == machine::InstructionKind::Return;
        });
    const auto save_transfers = static_cast<unsigned>(returns) + 1;
    const bool for_size = optimizing_for_size(options_);
    const bool unwind = options_.unwind_tables || options_.asynchronous_unwind_tables;
    // Late spill homes can still cross the probe threshold. Price a push
    // when the frame can use one based on the storage known during coloring.
    const bool push_gpr = for_size && !dynamic_stack && !realigned_stack &&
        std::ranges::none_of(current_.stack_slots, [](const auto& slot) {
            return !slot.elided && slot.size > max_unprobed_frame_storage;
        });
    const auto general = [&](std::uint32_t id) {
        return current_.virtual_register_classes[id] == machine::VirtualRegisterClass::Integer;
    };
    // ModRM.reg and VEX.vvvv already have their high bit in VEX2.
    struct EncodingUses { unsigned extended{}, low_byte{}, accumulator{}; };
    std::vector<EncodingUses> encoding_uses(count);
    const bool avx = subtarget_.has_feature(Feature::Avx);
    const auto price_prefix = [&](machine::Register reg, unsigned bytes = 1, bool low_byte = false) {
        if (reg.kind != machine::RegisterKind::Virtual) return;
        encoding_uses[reg.id].extended += bytes;
        if (low_byte) encoding_uses[reg.id].low_byte += bytes;
    };
    const auto price_accumulator = [&](const machine::Instruction& op) {
        if (op.uses.empty()) return;
        const bool branch = op.kind == machine::InstructionKind::ConditionalBranch;
        const auto opcode = branch || op.opcode == Opcode::Select
            ? op.condition_predicate : op.opcode;
        if (!has_property(opcode, OpcodeProperty::Immediate)) return;
        const auto base = base_opcode(opcode);
        const bool compare = has_property(base, OpcodeProperty::Comparison);
        const bool test = has_property(base, OpcodeProperty::Test);
        if (!compare && !test && (base == Opcode::Mul || scalar_arithmetic(base).empty()))
            return;
        const auto source = op.uses.front();
        if (source.mode.bits > 64 || op.operands.size() < 2) return;
        const auto* immediate = std::get_if<machine::ImmediateOperand>(
            &(branch ? op.operands.back() : op.operands[1]));
        if (!immediate || immediate->high != 0) return;
        auto bits = source.mode.bits;
        if (base == Opcode::And && bits == 64 &&
            immediate->value <= std::numeric_limits<std::uint32_t>::max()) bits = 32;
        // Group-1 ALU and CMP can use an imm8 for a sign-extended
        // value. TEST always uses the full immediate for its width.
        auto value = static_cast<std::int64_t>(immediate->value);
        if (bits == 16) value = static_cast<std::int16_t>(value);
        if (bits == 32) value = static_cast<std::int32_t>(value);
        if (!test && bits != 8 && std::in_range<std::int8_t>(value)) return;
        if (bits == 8 && !test && !compare && for_size && options_.peephole2 && immediate->value == 1 &&
            (base == Opcode::Add || base == Opcode::Sub) && !defines_arithmetic_flags(op))
            return;
        const auto reg = compare || test ? source : op.defs.front();
        if (reg.kind == machine::RegisterKind::Virtual && general(reg.id))
            ++encoding_uses[reg.id].accumulator;
    };
    machine::for_each_instruction(current_, [&](const machine::Instruction& op) {
        if (is_phi(op) || op.kind == machine::InstructionKind::Call ||
            op.kind == machine::InstructionKind::Return) return;
        price_accumulator(op);
        const auto first_def = op.defs.empty() ? machine::Register{} : op.defs.front();
        const auto base = base_opcode(op.opcode);
        if (avx && !scalar_float_arithmetic(base).empty() && op.uses.size() > 1) {
            if (has_property(op.opcode, OpcodeProperty::Memory)) {
                for (std::size_t i = 1; i < op.uses.size(); ++i) price_prefix(op.uses[i]);
            } else {
                const auto lhs = op.uses[0], rhs = op.uses[1];
                const bool commute = (base == Opcode::Fadd || base == Opcode::Fmul) &&
                    rematerialized_immediate(current_, lhs) && !rematerialized_immediate(current_, rhs);
                price_prefix(commute ? lhs : rhs);
            }
            return;
        }
        const bool vector_memory = op.opcode == Opcode::VindexedLoad || op.opcode == Opcode::VindexedStore ||
            op.opcode == Opcode::VpointerLoad || op.opcode == Opcode::VpointerStore ||
            op.opcode == Opcode::VmaskedStore ||
            op.opcode == Opcode::VglobalLoad || op.opcode == Opcode::VglobalStore;
        if (vector_memory && avx) {
            const auto vector = op.defs.empty() ? op.uses.back() : first_def;
            if (memory_vector_width(subtarget_, vector) < 512) {
                for (auto reg : op.uses)
                    if (reg.kind == machine::RegisterKind::Virtual && general(reg.id)) price_prefix(reg);
            }
            return;
        }
        const bool shift = base == Opcode::Vshl || base == Opcode::VshrS || base == Opcode::VshrU;
        const bool packed = base == Opcode::Vadd || base == Opcode::Vsub || base == Opcode::Vmul ||
            base == Opcode::Vand || base == Opcode::Vor || base == Opcode::Vxor ||
            base == Opcode::Vsdiv || shift;
        if (avx && packed && !op.defs.empty()) {
            const auto shape = vector_shape(op);
            const auto width = shape.floating ? floating_operation_width(subtarget_, options_, first_def)
                : integer_operation_width(subtarget_, options_, op, shape);
            if (width == 0 || width >= 512) return;
            if (shape.floating || vex_packed_integer_form(subtarget_, width)) {
                if (shift && op.uses.size() == 1) {
                    price_prefix(op.uses[0]);
                } else if (op.uses.size() == 3 && op.operands.size() == 6 && op.may_load) {
                    price_prefix(op.uses[1]);
                    price_prefix(op.uses[2]);
                } else if (base == Opcode::Vmul && !shape.floating && shape.element_bits == 64) {
                    // AVX2 decomposes qword products into dword products and
                    // shifts, with a direct AVX-512DQ form where available.
                    if (!subtarget_.has_feature(Feature::Avx512dq) ||
                        !subtarget_.has_feature(Feature::Avx512vl)) {
                        price_prefix(op.uses[0], 2);
                        price_prefix(op.uses[1], 3);
                    }
                } else if (!shift && op.uses.size() >= 2 &&
                           !(base == Opcode::Vmul && !shape.floating && shape.element_bits == 32)) {
                    price_prefix(op.uses[1]);
                }
                return;
            }
        }
        if (avx && (base == Opcode::Fextend || base == Opcode::Ftruncate ||
                    base == Opcode::ScalarClearFloat)) {
            price_prefix(op.uses.empty() ? first_def : op.uses.front());
            return;
        }
        if ((base == Opcode::VreduceExtremum || base == Opcode::VreduceAdd || base == Opcode::VreduceXor ||
             base == Opcode::VreduceAnd || base == Opcode::VreduceOr) &&
            first_def.kind == machine::RegisterKind::Virtual && general(first_def.id) &&
            first_def.mode.bits <= 32) {
            // The packed reduction ends with a GPR extraction and
            // may then mask the result or combine it with a seed.
            price_prefix(first_def, first_def.mode.bits < 32 ? 2 : 1);
            if (op.uses.size() == 2) {
                const bool byte = first_def.mode.bits == 8;
                price_prefix(first_def, 1, byte);
                price_prefix(op.uses.front(), 1, byte);
            }
            return;
        }
        if (avx && (base == Opcode::Fneg ||
                    (has_property(op.opcode, OpcodeProperty::Vector) && !packed))) return;
        if (base == Opcode::ScalarIntToFloat && !op.uses.empty()) {
            const auto source = op.uses.front();
            if (source.mode.bits == 32) {
                price_prefix(source);
                if (!avx || op.ties.empty()) price_prefix(first_def);
            }
            return;
        }
        const bool narrow_result = base == Opcode::Zext && !op.uses.empty() &&
            op.uses.front().mode.bits <= 32;
        const bool legacy_w = !narrow_result && !vector_memory &&
            ((first_def.mode.bits == 64 && first_def.kind == machine::RegisterKind::Virtual &&
              general(first_def.id)) ||
             (first_def.mode.bits == 0 && !op.uses.empty() && op.uses.back().mode.bits == 64 &&
              op.uses.back().kind == machine::RegisterKind::Virtual && general(op.uses.back().id)));
        const auto price_rex = [&](machine::Register reg) {
            if (reg.kind != machine::RegisterKind::Virtual || legacy_w ||
                (avx && reg.mode.bits > 128)) return;
            const auto bits = base == Opcode::Trunc ? first_def.mode.bits : reg.mode.bits;
            price_prefix(reg, 1, general(reg.id) && bits == 8);
        };
        for (auto reg : op.defs) price_rex(reg);
        for (auto reg : op.uses)
            if (std::ranges::find(op.defs, reg) == op.defs.end()) price_rex(reg);
    });
    std::vector<const machine::Instruction*> defining(count);
    native::RegisterFile file;
    native::CallPreservation own;
    const bool lend = options_.optimize_for == OptimizationGoal::Speed && options_.register_allocation &&
        !hir_.function(current_.source).naked && std::ranges::any_of(block_loop_depth, [](unsigned depth) { return depth != 0; });
    const auto problem = [&] {
        const auto identity = [](std::string_view name) -> std::optional<machine::PhysicalRegisterId> {
            if (const auto* view = find_register_view(name)) return machine::PhysicalRegisterId{view->storage_id};
            return std::nullopt;
        };
        const std::array frame{*identity("rbp")};
        const auto released = reserve_frame_pointer ? std::span<const machine::PhysicalRegisterId>{}
                                                   : std::span<const machine::PhysicalRegisterId>{frame};
        file = native::build_register_file(subtarget_.target(), options_, *function_abi, identity, released);
        file.units.resize(std::max<std::size_t>(file.units.size(), flags_storage.value + 1));
        native::DenseSet reservations(file.units.size());
        file.reserved.each([&](auto unit) { reservations.insert(unit); });
        file.reserved = std::move(reservations);
        if (current_.frame.cfa_anchor_register) file.reserved.insert(current_.frame.cfa_anchor_register->value);

        const auto add_class = [&](const auto& volatile_colors, const auto& preserved_colors) {
            auto& colors = file.classes.emplace_back().order;
            for (const auto& palette : {std::cref(volatile_colors), std::cref(preserved_colors)}) {
                for (const auto id : palette.get()) {
                    const native::RegisterCandidate candidate{static_cast<std::uint16_t>(id.value)};
                    if (file.available(candidate)) colors.push_back(candidate);
                }
            }
        };
        add_class(integer_colors, preserved_integer_colors);
        add_class(floating_colors, preserved_floating_colors);
        file.class_rules.push_back({machine::VirtualRegisterClass::Integer, 1, 64, 0});
        file.class_rules.push_back({machine::VirtualRegisterClass::Floating, 1, 64, 1});
        file.class_rules.push_back({machine::VirtualRegisterClass::Vector, 1,
                                    static_cast<std::uint16_t>(allocatable_vector_bits), 1});
        for (const auto& unit : file.units) {
            const auto* view = unit.bits ? canonical_storage_view(unit.id) : nullptr;
            own.preserved_bits.push_back(view && !function_may_clobber(*view) ? unit.bits : 0);
        }
        native::AllocationPolicy policy;
        policy.priority = native::AllocationPriority::Degree;
        policy.prioritize_spill_cost = true;
        policy.frame_cost_unit = 16;
        policy.exchange = for_size ? native::AllocationPolicy::Exchange::Size : native::AllocationPolicy::Exchange::Speed;
        const bool dispatch = std::ranges::any_of(current_.blocks, [](const auto& block) {
            return block.successors.size() > 1 && !block.instructions.empty() &&
                block.instructions.back().kind == machine::InstructionKind::IndirectBranch;
        });
        if (options_.optimize_for == OptimizationGoal::Speed && dispatch) {
            const auto move = subtarget_.instruction_cost(Instruction::Movq);
            if (move.available)
                policy.dispatch_load_cost = cache_hit_latency / std::max(1U, move.issue);
            if (policy.dispatch_load_cost)
                policy.call_split = [](const native::CallSplitCosts& costs) {
                    return costs.uses + 1 >= 2 * costs.calls;
                };
        }
        if (for_size) policy.copy_move_bytes = [&](std::uint32_t id) {
            // With no preserved colors, keep the existing edge order.
            return general(id) || !preserved_floating_colors.empty() ? 3U : 0U;
        };
        if (options_.cprop_registers)
            policy.parallel_exchange_cost = [](unsigned bits, std::uint32_t storage) {
                const auto* view = canonical_storage_view({storage});
                return bits == 64 && view && view->register_class == RegisterClass::integer ? 1U : 0U;
            };
        policy.is_phi = is_phi;
        policy.copy_affinities = options_.cprop_registers;
        policy.stack_home_interference = true;
        policy.track_fixed_operands = true;
        policy.encoding_cost = [&](std::uint32_t id, native::RegisterCandidate color) {
            // Avoid reshuffling long-lived address and integer ranges
            // for prefix bytes at speed. A qword data form already has W.
            const auto number = canonical_storage_view({color.first})->encoding_number;
            const auto& uses = encoding_uses[id];
            const auto accumulator = number != 0 ? uses.accumulator : 0U;
            if (!for_size && general(id) && current_.virtual_registers[id].bits > 32)
                return accumulator;
            return accumulator + (number >= 8 ? uses.extended
                                  : number >= 4 ? uses.low_byte : 0U);
        };
        policy.ranked_endpoints = [&](std::uint32_t id) {
            std::vector<native::RankedEndpoint> ranks;
            const auto append = [&](std::optional<machine::PhysicalRegisterId> endpoint,
                                    unsigned rank, bool reserve_affinities = false) {
                if (endpoint)
                    ranks.push_back({static_cast<std::uint16_t>(endpoint->value), rank, reserve_affinities});
            };
            append(parameter_endpoints[id], 1);
            append(direct_return_endpoints[id], 2, true);
            append(fixed_argument_endpoints[id], 3);
            append(fixed_result_endpoints[id], 4);
            return ranks;
        };
        policy.destructive = [&](const machine::Instruction& operation) -> std::vector<machine::OperandTie> {
            if (!operation.ties.empty()) return {operation.ties.begin(), operation.ties.end()};
            // Low and high products can overwrite either dead input. A word
            // interleave can overwrite only the low-product operand.
            if (operation.opcode == Opcode::VwordLowProduct || operation.opcode == Opcode::VwordSignedHigh ||
                operation.opcode == Opcode::VwordUnsignedHigh) return {{0, 0}, {0, 1}};
            if (operation.opcode == Opcode::VwordZipLow || operation.opcode == Opcode::VwordZipHigh)
                return {{0, 0}};
            if (!avx && operation.defs.size() == 1 && operation.uses.size() == 2 &&
                operation.defs.front().mode.bits == 128) {
                if (operation.opcode == Opcode::Vadd || operation.opcode == Opcode::Vmul ||
                    operation.opcode == Opcode::Vand || operation.opcode == Opcode::Vor ||
                    operation.opcode == Opcode::Vxor) return {{0, 0}, {0, 1}};
                if (operation.opcode == Opcode::Vsub || operation.opcode == Opcode::Vsdiv ||
                    operation.opcode == Opcode::VshuffleSingles || operation.opcode == Opcode::VpermuteLanes) return {{0, 0}};
            }
            if (operation.defs.size() != 1 || operation.uses.empty() ||
                operation.defs.front().mode.bits > 64) return {};
            const auto base = x86_64::base_opcode(operation.opcode);
            if (!avx && !scalar_float_arithmetic(base).empty()) {
                if ((base == Opcode::Fadd || base == Opcode::Fmul) && operation.uses.size() == 2 &&
                    !has_property(operation.opcode, OpcodeProperty::Memory)) return {{0, 0}, {0, 1}};
                return {{0, 0}};
            }
            if (!scalar_arithmetic(base).empty()) {
                if (base != Opcode::Sub && operation.uses.size() == 2 &&
                    !has_property(operation.opcode, OpcodeProperty::Memory) &&
                    !has_property(operation.opcode, OpcodeProperty::Immediate))
                    return {{0, 0}, {0, 1}};
                return {{0, 0}};
            }
            const auto from = operation.uses.front().mode.bits;
            const auto to = operation.defs.front().mode.bits;
            // A truncation can keep its low bits in the input register.
            // A widening MOVZX normally writes either register.
            if (base == Opcode::Trunc ||
                (base == Opcode::Zext && std::ranges::any_of(operation.allocation_operands,
                 [](const auto& operand) {
                     return operand.kind == machine::AllocationOperand::Kind::PreserveLowBits;
                 })) ||
                (!options_.peephole2 && from < to &&
                 (base == Opcode::Sext || (base == Opcode::Zext && from < 32))) ||
                !variable_shift(base).empty() || base == Opcode::Neg || base == Opcode::Not ||
                base == Opcode::Bswap)
                return {{0, 0}};
            if (operation.opcode == Opcode::Select && operation.uses.size() >= 2) {
                const auto last = static_cast<std::uint16_t>(operation.uses.size() - 1);
                if (operation.condition_predicate == Opcode::SubBorrowImm)
                    return {{0, 0}};
                return {{0, static_cast<std::uint16_t>(last - 1)}, {0, last}};
            }
            return {};
        };
        auto allocation = native::build_allocation_problem(current_, file, policy);
        std::vector<std::uint64_t> frequencies;
        const auto move = subtarget_.instruction_cost(Instruction::Movq);
        const auto push = find_instruction_cost(subtarget_.target(), "pushq");
        const auto pop = find_instruction_cost(subtarget_.target(), "popq");
        if (push && pop && !dynamic_stack && !realigned_stack &&
            options_.shrink_wrap && options_.shrink_wrap_separate &&
            options_.optimize_for == OptimizationGoal::Speed &&
            !allocation.calls.empty() && !current_.frame.elide_incoming_saves && move.available) {
            // A frame save runs on entry and on one exit. A caller save
            // pays the reload latency but only on paths through the call.
            frequencies = native::estimated_block_frequencies(current_, 65536);
            policy.cheaper_split = [&](std::uint32_t id, native::RegisterCandidate color) {
                if (!general(id)) return false;
                std::uint64_t calls = 0;
                for (const auto index : allocation.values[id].calls) {
                    const auto& call = allocation.calls[index];
                    if (!call.preservation.preserves(color, current_.virtual_registers[id].bits))
                        calls += frequencies[call.block];
                }
                const auto save = subtarget_.instruction_cost(*push).issue +
                                  subtarget_.instruction_cost(*pop).issue;
                const auto split = std::uint64_t{2} * move.issue + cache_hit_latency;
                return calls * split < frequencies[current_.entry.value] * save;
            };
        }
        std::vector<std::uint64_t> integer_home_bytes(count);
        // Settling scratch conflicts consumes these effects and may
        // repeat allocation. Keep them for the final recoloring test.
        const auto home_effects = allocation.home_effects;
        if (for_size && !preserved_integer_colors.empty()) {
            // Count each operand once per instruction. Homes used directly
            // by an instruction only add the address bytes, while a
            // staged input needs a separate load or materialization.
            machine::for_each_instruction(current_, [&](const machine::Instruction& inst) {
                const auto is_integer = [&](machine::Register reg) {
                    return reg.kind == machine::RegisterKind::Virtual && general(reg.id) && eligible[reg.id];
                };
                const auto home_move = [](machine::Register reg) {
                    return 4U + (reg.mode.bits == 16 || reg.mode.bits == 64);
                };
                // PHI transfers in a dispatch loop are separate instructions
                // on each changing edge, including repeated source values.
                if (dispatch && is_phi(inst) && inst.defs.size() == 1) {
                    const auto result = inst.defs.front();
                    for (auto source : inst.uses) {
                        if (source == result) continue;
                        if (is_integer(result)) integer_home_bytes[result.id] += home_move(result);
                        if (is_integer(source)) integer_home_bytes[source.id] += home_move(source);
                    }
                    return;
                }
                for (std::size_t i = 0; i < inst.uses.size(); ++i) {
                    const auto reg = inst.uses[i];
                    const auto earlier = std::span(inst.uses).first(i);
                    if (!is_integer(reg) || std::ranges::find(earlier, reg) != earlier.end())
                        continue;
                    if (const auto& literal = current_.rematerialized_immediates[reg.id]) {
                        const auto value = static_cast<std::int64_t>(literal->value);
                        integer_home_bytes[reg.id] += reg.mode.bits == 64
                            ? (std::in_range<std::int32_t>(value) ? 7 : 10)
                            : reg.mode.bits <= 8 ? 2 : reg.mode.bits <= 16 ? 4 : 5;
                        continue;
                    }
                    const auto opcode = inst.kind == machine::InstructionKind::ConditionalBranch
                        ? inst.condition_predicate : inst.opcode;
                    const auto base = base_opcode(opcode);
                    const bool memory_source = i == 1 && inst.uses.size() == 2 &&
                        !has_property(opcode, OpcodeProperty::Memory) &&
                        !has_property(opcode, OpcodeProperty::Floating) &&
                        (!scalar_arithmetic(base).empty() ||
                         has_property(base, OpcodeProperty::Comparison) ||
                         has_property(base, OpcodeProperty::Test));
                    integer_home_bytes[reg.id] += memory_source ? 2U : home_move(reg);
                }
                const auto ties = policy.destructive(inst);
                for (std::size_t i = 0; i < inst.defs.size(); ++i) {
                    const auto reg = inst.defs[i];
                    if (!is_integer(reg) || current_.rematerialized_immediates[reg.id]) continue;
                    integer_home_bytes[reg.id] += home_move(reg);
                    if (std::ranges::any_of(ties, [&](auto tie) {
                        return tie.definition == i && is_integer(inst.uses[tie.use]);
                    })) {
                        // The home gets the result after the tied input
                        // has been copied to a work register.
                        integer_home_bytes[reg.id] += 2U + (reg.mode.bits == 16 || reg.mode.bits == 64);
                    }
                }
            });
            policy.save_benefit = [&](const auto& assignments, std::uint16_t unit, std::uint64_t bytes) {
                if (canonical_storage_view({unit})->register_class != RegisterClass::integer)
                    return bytes;
                for (const auto& effect : home_effects) {
                    const auto uses_save = [&](auto trigger) {
                        return assignments[trigger.value] == machine::PhysicalRegisterId{unit};
                    };
                    if (!std::ranges::any_of(effect.triggers, uses_save) ||
                        !std::ranges::all_of(effect.triggers, [&](auto trigger) {
                            return assignments[trigger.value].has_value();
                        })) continue;
                    // Dropping a save can force other operands out of a
                    // staging register. Price the resulting displacement.
                    effect.affected.each([&](std::size_t id) {
                        if (assignments[id] && effect.units.contains(assignments[id]->value))
                            bytes += 2U + (current_.virtual_registers[id].bits >= 64);
                    });
                }
                return bytes;
            };
        }
        shared_gpr_ranges_.assign(count, false);
        for (std::uint32_t id = 0; id < count; ++id) {
            auto& value = allocation.values[id];
            const bool integer = general(id);
            if (!eligible[id]) {
                value.active = false;
                value.candidates.clear();
                continue;
            }
            shared_gpr_ranges_[id] = integer;
            current_.virtual_register_assignments[id].reset();
            if (!integer) {
                // x86 SIMD expansions already supply the physical
                // exclusions, including their legal scratch endpoints.
                value.forbidden = file.reserved;
                if (!allocation.reservations.empty()) value.forbidden.unite(allocation.reservations[id]);
                // Selected code can retain homes for unused SIMD ranges;
                // give those ranges a color as the local selector did.
                value.active = true;
            }
            if (for_size) value.fresh_save_budget = integer
                ? integer_home_bytes[id] : 6 * (value.uses + 1);
            else if (!integer) value.fresh_save_budget = value.spill_cost;
            const bool literal = current_.rematerialized_immediates[id].has_value();
            // An operand of the reading instruction.
            if (literal) value.formation = 0;
            if (!integer) {
                if (literal && (!value.calls.empty() || current_.virtual_register_classes[id] ==
                                                       machine::VirtualRegisterClass::Vector)) {
                    value.active = false;
                    value.candidates.clear();
                    continue;
                }
                const auto append = [&](std::optional<machine::PhysicalRegisterId> storage) {
                    if (!storage) return;
                    const native::RegisterCandidate candidate{static_cast<std::uint16_t>(storage->value)};
                    const auto* view = canonical_storage_view(*storage);
                    if (view && view->register_class == RegisterClass::simd &&
                        file.available(candidate) &&
                        std::ranges::find(value.candidates, candidate) == value.candidates.end()) {
                        value.candidates.push_back(candidate);
                    }
                };
                if (literal) {
                    std::erase_if(value.candidates, [&](auto color) { return own.preserved_bits[color.first]; });
                    value.rematerializable = true;
                }
                append(direct_return_endpoints[id]);
                append(fixed_result_endpoints[id]);
                if (parameter_endpoints[id] && own.preserved_bits[parameter_endpoints[id]->value])
                    append(parameter_endpoints[id]);
                // A rank without a legal color must not affect range order.
                std::erase_if(value.ranked_endpoints, [&](auto endpoint) {
                    return std::ranges::find(value.candidates, endpoint.unit, &native::RegisterCandidate::first) ==
                        value.candidates.end();
                });
            }
            // A split stores and reloads the home at each call.
            if (literal || ((!policy.call_split || !integer) && value.uses + 1 < 2 * value.calls.size())) {
                std::erase_if(value.candidates, [&](auto color) {
                    return allocation.needs_call_split(id, color, current_.virtual_registers[id].bits) &&
                           (literal || !policy.cheaper_split || !policy.cheaper_split(id, color));
                });
            }
        }
        policy.price_register_saves = !current_.frame.elide_incoming_saves;
        policy.amortize_register_saves = for_size;
        policy.save_cost = [&](const native::DenseSet&, std::uint16_t unit) {
            const auto* view = canonical_storage_view({unit});
            if (!for_size) return save_transfers;
            const auto format = subtarget_.object_format();
            const auto extended = view->encoding_number >= 8;
            const bool gpr = view->register_class == RegisterClass::integer;
            if (gpr && push_gpr) {
                const auto transfer = 1U + extended;
                if (!unwind) return save_transfers * transfer;
                if (format == ObjectFormat::Coff) return save_transfers * transfer + 2U;
                // Estimate short DWARF location advances and CFA changes
                // as well as the saved-register rule at each boundary.
                const auto cfa = options_.omit_frame_pointer ? 2U : 0U;
                const auto restore = 2U + cfa;
                return save_transfers * transfer + 3U + cfa +
                    static_cast<unsigned>(returns) * restore;
            }
            const auto transfer = gpr ? 5U : 6U + extended;
            const auto record = !unwind ? 0U : format == ObjectFormat::Coff ? 4U : 2U;
            return save_transfers * transfer + record;
        };
        policy.split_cost = [&](std::uint32_t id, native::RegisterCandidate color) -> std::uint64_t {
            std::uint64_t cost = 0;
            for (const auto index : allocation.values[id].calls) {
                const auto& call = allocation.calls[index];
                if (call.preservation.preserves(color, current_.virtual_registers[id].bits)) continue;
                const auto depth = block_loop_depth[current_.blocks[call.block].id.value];
                cost += for_size ? (general(id) ? 10U : 12U)
                    : std::uint64_t{2} << (std::min(5U, depth) * 4U);
            }
            return cost;
        };
        (void)native::color_registers(current_, file, own, policy, allocation);
        for (const auto& block : current_.blocks)
            for (const auto& value : block.instructions)
                for (const auto reg : value.defs)
                    if (reg.kind == machine::RegisterKind::Virtual) defining[reg.id] = &value;
        const auto can_recolor = [&](std::uint32_t member, auto old, auto color,
                                     std::optional<std::uint32_t> join) {
            const auto& candidate = allocation.values[member];
            if (!eligible[member] || !general(member) || !defining[member] ||
                is_phi(*defining[member]) || parameter_endpoints[member] ||
                fixed_result_endpoints[member] || fixed_argument_endpoints[member] ||
                direct_return_endpoints[member] || !candidate.backedges.empty() ||
                !candidate.endpoints.empty() || !candidate.ranked_endpoints.empty() ||
                std::ranges::any_of(candidate.forward_phis, [&](auto phi) { return phi != join; }) ||
                (!allocation.reservations.empty() && allocation.reservations[member].contains(color->value)) ||
                candidate.forbidden.contains(color->value) ||
                std::ranges::find(candidate.candidates, color->value, &native::RegisterCandidate::first)
                    == candidate.candidates.end() ||
                allocation.needs_call_split(member, {static_cast<std::uint16_t>(color->value)},
                                         current_.virtual_registers[member].bits) ||
                std::ranges::any_of(candidate.neighbors, [&](auto other) {
                    return current_.virtual_register_assignments[other] == color;
                })) return false;
            // Preserve both sides of each active home scratch conflict.
            return std::ranges::none_of(home_effects, [&](const auto& effect) {
                return effect.affected.contains(member) &&
                    (effect.units.contains(old->value) || effect.units.contains(color->value)) &&
                    (effect.triggers.empty() || std::ranges::any_of(effect.triggers, [&](auto value) {
                        return !current_.virtual_register_assignments[value.value];
                    }));
            });
        };
        // A forward phi can take a load directly in its own register after
        // coloring, without reserving low-priority colors ahead of loop webs.
        for (std::uint32_t id = 0; id < count; ++id) {
            if (!defining[id] || !is_phi(*defining[id])) continue;
            const auto color = current_.virtual_register_assignments[id];
            if (!color) continue;
            for (const auto source : allocation.values[id].forward_phis) {
                const auto* definition = defining[source];
                const auto& range = allocation.values[source];
                const auto old = current_.virtual_register_assignments[source];
                if (!definition || !eligible[source] || !range.backedges.empty() ||
                    parameter_endpoints[source] || fixed_result_endpoints[source] ||
                    fixed_argument_endpoints[source] || direct_return_endpoints[source] ||
                    (!allocation.reservations.empty() && allocation.reservations[source].contains(color->value)) ||
                    allocation.needs_call_split(source, {static_cast<std::uint16_t>(color->value)},
                                             current_.virtual_registers[source].bits)) continue;
                if (definition->opcode != Opcode::Load && definition->opcode != Opcode::PointerLoad &&
                    definition->opcode != Opcode::IndexedLoad && definition->opcode != Opcode::Constant) {
                    if (options_.optimize_for != OptimizationGoal::Speed || !old || old == color ||
                        !general(source) || range.forward_phis.size() != 1 ||
                        scalar_arithmetic(base_opcode(definition->opcode)).empty()) continue;
                    // Recolor the whole set of coalesced operands or leave it alone.
                    std::vector<std::uint32_t> group{source};
                    std::size_t i = 0;
                    for (; i < group.size() && can_recolor(group[i], old, color, id); ++i) {
                        const auto& member = allocation.values[group[i]];
                        for (const auto* partners : {&member.destructive, &member.affinities})
                            for (const auto other : *partners)
                                if (current_.virtual_register_assignments[other] == old &&
                                    std::ranges::find(group, other) == group.end()) group.push_back(other);
                    }
                    if (i == group.size())
                        for (const auto member : group) current_.virtual_register_assignments[member] = color;
                    continue;
                }
                if (std::ranges::none_of(range.neighbors,
                    [&](std::uint32_t other) {
                        return current_.virtual_register_assignments[other] == color;
                    })) current_.virtual_register_assignments[source] = color;
            }
        }

        // A shared SSE dividend or minuend needs a copy at every
        // destructive use unless one result took its register. In
        // that case keep the literal. Otherwise materialize it in
        // the results directly and drop the hoisted load.
        if (!avx && options_.optimize_for == OptimizationGoal::Speed) {
            auto& colors = current_.virtual_register_assignments;
            for (std::uint32_t id = 0; id < count; ++id) {
                auto& range = allocation.values[id];
                if (!colors[id] || !current_.rematerialized_immediates[id] ||
                    !defining[id] || defining[id]->opcode != Opcode::Fconstant ||
                    range.uses < 2 || range.destructive.size() != range.uses) continue;
                if (std::ranges::all_of(range.destructive, [&](auto other) {
                    const auto* use = defining[other];
                    return colors[other] && colors[other] != colors[id] && use &&
                        (use->opcode == Opcode::Fdiv || use->opcode == Opcode::Fsub) &&
                        use->uses.front().id == id;
                })) {
                    colors[id].reset();
                    // A home-effect retry must leave the recipe in place.
                    range.active = false;
                    range.candidates.clear();
                }
            }
        }
        native::settle_home_register_effects(current_, file, own, policy, allocation);
        if (options_.cprop_registers) {
            allocation.home_effects = home_effects;
            native::recolor_copies(current_, file, own, policy, allocation,
                                   native::estimated_block_frequencies(current_, 65536));
        }
        // A dword write clears the upper half. Allocation can tie the
        // low bits to the producer before the wider result gets a home.
        // Retry that tie without breaking another coalesced operand.
        if (options_.peephole2 && options_.optimize_for == OptimizationGoal::Speed) {
            for (std::uint32_t id = 0; id < count; ++id) {
                const auto* op = defining[id];
                if (!op || op->opcode != Opcode::Zext || op->uses.size() != 1 ||
                    op->uses.front().kind != machine::RegisterKind::Virtual ||
                    op->uses.front().mode != machine::i32 || current_.virtual_registers[id].bits != 64) continue;
                const auto input = op->uses.front().id;
                const auto& range = allocation.values[id];
                const auto old = current_.virtual_register_assignments[id];
                auto color = current_.virtual_register_assignments[input];
                const auto* producer = defining[input];
                if (!old || !color || !range.calls.empty() || !producer || !writes_dword_value(*producer)) continue;
                // The extension can get its color first. Keep the pair
                // together if a destructive input can be overwritten.
                if (old == color) {
                    if (!options_.cprop_registers || producer->uses.size() != 1 ||
                        producer->uses.front().kind != machine::RegisterKind::Virtual ||
                        allocation.values[input].uses != 1 || !allocation.values[input].calls.empty() ||
                        overwritten_sources(*producer).empty()) continue;
                    // MOVZX and LEA already take an independent source.
                    if (producer->opcode == Opcode::AndImm || producer->opcode == Opcode::ShlImm) {
                        const auto imm = std::get<machine::ImmediateOperand>(producer->operands[1]).value;
                        if (producer->opcode == Opcode::AndImm ? imm == 255 || imm == 65535 : imm % 32 == 1) continue;
                    }
                    color = current_.virtual_register_assignments[producer->uses.front().id];
                    if (!color || color == old || !can_recolor(input, old, color, std::nullopt)) continue;
                }
                if (!can_recolor(id, old, color, std::nullopt)) continue;
                const auto coalesced = [&](auto other) {
                    return other != input && current_.virtual_register_assignments[other] == old;
                };
                if (std::ranges::none_of(range.destructive, coalesced) &&
                    std::ranges::none_of(range.affinities, coalesced)) {
                    current_.virtual_register_assignments[input] = color;
                    current_.virtual_register_assignments[id] = color;
                }
            }
        }
        // A home form can still need its scratch after another
        // operand moves into a register. Keep those exclusions for
        // the later loop trials, including the original spills.
        if (lend) for (const auto& effect : home_effects)
            effect.affected.each([&](std::size_t id) { allocation.values[id].forbidden.unite(effect.units); });
        return allocation;
    }();

    for (auto* store : deferred_store_scratch)
        if (!assigned(store->uses.back())) append_fixed_clobber(*store, r10->storage_name, machine::i64);
    for (auto* branch : deferred_compare_scratch)
        if (!assigned(branch->uses.front())) append_fixed_clobber(*branch, "rdx", machine::i64);
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            // Edge copy cycles use physical liveness to find a free
            // scratch. A conditional clobber left on a register form
            // would hide a live value from that search.
            if (!instruction.clobbers.empty() && home_only_simd(instruction)) {
                const auto needs_home = [&](machine::Register reg) {
                    return is_simd_register(reg) && !assigned(reg);
                };
                if (std::ranges::none_of(instruction.uses, needs_home) &&
                    std::ranges::none_of(instruction.defs, needs_home)) {
                    std::erase_if(instruction.clobbers, [&](machine::Register reg) {
                        return reg.kind == machine::RegisterKind::Physical &&
                            (reg.id == scratches[0].value || reg.id == scratches[1].value);
                    });
                }
            }
            if (!rdx || !folded_compare(instruction) ||
                !current_.virtual_register_assignments[instruction.uses.front().id]) {
                continue;
            }
            std::erase_if(instruction.clobbers, [&](machine::Register reg) {
                return reg.kind == machine::RegisterKind::Physical &&
                       reg.id == rdx->storage_id;
            });
        }
    }

    const auto split_home = native::mark_call_splits(current_, problem);

    // Color the homes that can see spills or call splits.
    std::vector<std::uint32_t> spill_order;
    for (std::uint32_t id = 0; id < count; ++id) {
        if (split_home.contains(id) || (!current_.virtual_register_assignments[id] &&
                               !current_.rematerialized_immediates[id])) {
            spill_order.push_back(id);
        }
    }
    auto spill_colors = native::color_spill_homes(current_, problem, std::move(spill_order),
                                                 machine::next_frame_color(current_), !for_size);
    // A single-use loop PHI updated directly into its own backedge
    // home need not travel through a register at the top of the loop.
    if (options_.fold_memory_operands && !current_.calls_returns_twice) {
        for (std::uint32_t id = 0; id < count; ++id) {
            if (!spill_colors[id] || current_.virtual_register_assignments[id] ||
                !defining[id] || !immediate_home_update(*defining[id])) continue;
            const auto input = defining[id]->uses.front().id;
            const auto* header = defining[input];
            const auto& range = problem.values[input];
            if (!header || header->opcode != Opcode::Phi || !current_.virtual_register_assignments[input] ||
                range.uses != 1 || range.unspillable || !range.calls.empty() ||
                std::ranges::find(range.backedges, id) == range.backedges.end() ||
                std::ranges::any_of(range.neighbors, [&](auto other) {
                    return spill_colors[other] == spill_colors[id];
                })) continue;
            current_.virtual_register_assignments[input].reset();
            spill_colors[input] = spill_colors[id];
        }
    }
    for (auto& slot : current_.stack_slots) {
        if (slot.spill_for &&
            slot.spill_for->value < spill_colors.size() &&
            current_.virtual_register_classes[slot.spill_for->value] !=
                machine::VirtualRegisterClass::Memory) {
            slot.frame_color = spill_colors[slot.spill_for->value];
        }
    }

    if (lend && std::ranges::any_of(spill_colors, [](auto color) { return color.has_value(); })) {
        native::AllocationPolicy policy;
        policy.is_phi = is_phi;
        policy.lending_phi = Opcode::Phi;
        policy.split_reload_regions = true;
        const auto move = subtarget_.instruction_cost(Instruction::Movq);
        // A folded operand still reads the cache, but only a separate
        // load or store needs another instruction.
        const auto issue = std::max(1U, move.issue);
        const auto load = std::max(cache_hit_latency, static_cast<unsigned>(move.latency));
        native::lend_home_registers(current_, file, own, policy, problem,
            {load, load + issue, issue});
    }

    std::unordered_set<std::uint32_t> preserved_assignments;
    const auto* own_dynamic = dynamic_plans_.find(current_.source);
    const auto& own_views = own_dynamic ? own_dynamic->preserved_views
                                       : function_abi->call_preserved_views;
    const auto written = machine::virtual_writes(current_, machine::save_paths(current_));
    for (std::size_t id = 0; id < current_.virtual_register_assignments.size(); ++id) {
        const auto assignment = current_.virtual_register_assignments[id];
        if (!assignment || !written[id]) continue;
        const auto* view = canonical_storage_view(*assignment);
        if (!view || current_function_may_clobber(*view)) continue;
        const auto& colors = view->register_class == RegisterClass::simd
            ? preserved_floating_colors : preserved_integer_colors;
        if (preserved_view(own_views, *view) ||
            std::find(colors.begin(), colors.end(), *assignment) != colors.end())
            preserved_assignments.insert(assignment->value);
    }
    std::vector<std::uint32_t> ordered_preserved(
        preserved_assignments.begin(), preserved_assignments.end());
    std::sort(ordered_preserved.begin(), ordered_preserved.end());
    for (const auto storage : ordered_preserved) {
        add_preserved_storage(storage);
    }
    for (auto& block : current_.blocks)
        for (auto& instruction : block.instructions) {
            instruction.allocation_operands.clear();
            if (instruction.kind == machine::InstructionKind::Copy && instruction.defs.size() == 1 &&
                instruction.uses.size() == 1 && instruction.defs.front().kind == machine::RegisterKind::Virtual &&
                instruction.uses.front().kind == machine::RegisterKind::Virtual &&
                (instruction.defs.front().id >= count || instruction.uses.front().id >= count))
                instruction = integer_copy(instruction, instruction.defs.front(), instruction.uses.front());
        }
}

} // namespace cross::x86_64
