// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/backend.hpp"

#include "backend/native/control_flow.hpp"
#include "backend/native/jump_tables.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/word_offsets.hpp"
#include "target/arm/machine.hpp"

#include <algorithm>
#include <map>

namespace cross::arm {
namespace {

using machine::InstructionKind;
using native::register_operand;
using native::immediate_operand;

native::JumpTableCosts costs(const Subtarget& cpu, OptimizationGoal goal) {
    // Original Thumb scales the index separately and reads an absolute
    // target. Include the pool word that holds the table address.
    const Encoding state(cpu);
    if (state.t16) return {{2, 4}, {10, 16}, {2, 4}, {1, 2}, {2, 2}, {6, 10}, {3, 6}, 4, 2};
    // T32 dispatch loads its unsigned halfword offset relative to PC.
    // Layout can still shrink that to a byte for near destinations.
    if (state.thumb) return {{2, 4}, {6, 10}, {2, 4}, {1, 4}, {1, 2}, {5, 12}, {2, 8}, 2, 2};
    // A32 can guard the PC load itself. Its PC bias leaves a word
    // for the default branch even when the index needs no check.
    if (goal == OptimizationGoal::Speed)
        return {{2, 8}, {6, 12}, {1, 4}, {1, 4}, {1, 4}, {5, 12}, {2, 8}, 4, 4};
    return {{2, 8}, {9, 24}, {2, 8}, {1, 4}, {1, 4}, {5, 12}, {2, 8}, 4, 4};
}

std::optional<native::EqualityBranch> equality_branch(const machine::Block& block) {
    const auto& code = block.instructions;
    if (code.size() < 2 || code.back().kind != InstructionKind::ConditionalBranch) return {};
    const auto& cmp = code[code.size() - 2];
    if (cmp.opcode != Op::Cmp || cmp.uses.size() != 1 ||
        cmp.uses.front().kind != machine::RegisterKind::Virtual) return {};
    const auto& args = code.back().operands;
    const auto cond = std::get<machine::ImmediateOperand>(args.front()).value;
    if (cond > Ne) return {};
    const auto yes = std::get<machine::BlockOperand>(args[cond == Eq ? 1 : 2]).target;
    const auto no = std::get<machine::BlockOperand>(args[cond == Eq ? 2 : 1]).target;
    const auto key = std::get<machine::ImmediateOperand>(cmp.operands[1]).value;
    return native::EqualityBranch{cmp.uses[0], key, yes, no, {code.size() - 2}, 32};
}

void dispatch(machine::Function& f, const hir::Module& module, machine::Block& head, std::size_t index,
              Encoding encoding, OptimizationGoal goal) {
    auto& table = f.jump_tables[index];
    auto jump = std::move(head.instructions.back());
    head.instructions.pop_back();
    auto* block = &head;
    auto key = jump.uses.front();
    const auto temp = [&] { return native::clone_register(f, key); };
    const auto make = [&](Op op, machine::Register to, std::initializer_list<machine::Register> uses,
                          std::initializer_list<machine::Operand> operands) -> machine::Instruction& {
        auto& i = block->instructions.emplace_back();
        i.opcode = op;
        i.location = jump.location;
        i.inline_site = jump.inline_site;
        i.defs = {to};
        i.uses = uses;
        i.operands = operands;
        return i;
    };
    const auto immediate = [&](Op op, machine::Register to, unsigned n) {
        if (encoding.immediate(op, n)) make(op, to, {key}, {register_operand(key), immediate_operand(n)});
        else {
            const auto value = temp();
            make(Op::Literal, value, {}, {immediate_operand(n)});
            make(op, to, {key, value}, {register_operand(key), register_operand(value)});
        }
    };
    if (table.base) {
        const auto result = temp();
        immediate(Op::Sub, result, static_cast<unsigned>(table.base));
        key = result;
    }
    std::vector<machine::BlockId> destinations;
    for (auto entry : table.entries)
        if (std::ranges::find(destinations, entry) == destinations.end()) destinations.push_back(entry);
    const bool pc_load = !encoding.thumb && goal == OptimizationGoal::Speed;
    // A fallback that merges values needs an ordinary conditional
    // edge for the allocator to split and populate with copies.
    if (pc_load && table.bounded && encoding.immediate(Op::Cmp, static_cast<unsigned>(table.entries.size())) &&
        std::ranges::none_of(f.blocks[table.fallback.value].instructions,
                            [](const auto& i) { return i.opcode == Op::Phi; })) {
        jump.clobbers = {hard(apsr)};
        jump.uses = {key};
        jump.operands.front() = register_operand(key);
        head.instructions.push_back(std::move(jump));
        return;
    }
    if (table.bounded) {
        immediate(Op::Cmp, hard(apsr), static_cast<unsigned>(table.entries.size()));
        machine::Instruction check;
        check.location = jump.location;
        check.uses = {hard(apsr)};
        check.operands = {immediate_operand(Cs)};
        block = &native::checked_dispatch(f, head, table, destinations, std::move(check));
        if (pc_load) table.bounded = false; // The guard is now separate.
    }
    if (pc_load || encoding.table_branch(table.entries.size())) {
        jump.uses = {key};
        jump.operands = {register_operand(key), immediate_operand(index)};
        for (auto id : destinations) jump.operands.push_back(native::block_operand(id.value));
        block->instructions.push_back(std::move(jump));
        return;
    }
    machine::SymbolOperand symbol;
    symbol.name = table_name(module, f, index);
    symbol.jump_table = static_cast<unsigned>(index);
    const auto base = temp();
    const auto dest = temp();
    make(Op::Literal, base, {}, {symbol});
    if (encoding.t16) {
        const auto scaled = temp();
        make(Op::Lsl, scaled, {key}, {register_operand(key), immediate_operand(2)});
        make(Op::Ldr, dest, {base, scaled}, {register_operand(base), register_operand(scaled)}).may_load = true;
    } else make(Op::Ldr, dest, {base, key}, {register_operand(base), register_operand(key), immediate_operand(2)}).may_load = true;
    jump.uses = {dest};
    jump.operands = {register_operand(dest)};
    for (auto id : destinations) jump.operands.push_back(native::block_operand(id.value));
    block->instructions.push_back(std::move(jump));
}

bool floating_arguments(const AbiEntry& abi) {
    return std::ranges::any_of(abi.banks, [](const auto& bank) {
        return bank.register_class == "floating" && !bank.arguments.empty();
    });
}

// Match both results before folding a low product into an accumulator.
// An ordinary multiply has the same low bits for either signedness.
bool combine_products(machine::Function& f) {
    bool changed = false;
    std::vector<unsigned> uses(f.virtual_registers.size());
    for (const auto& block : f.blocks) for (const auto& i : block.instructions)
        for (auto r : i.uses) if (r.kind == machine::RegisterKind::Virtual) ++uses[r.id];
    std::vector<const machine::Instruction*> low_products(f.virtual_registers.size());
    for (auto& block : f.blocks) {
        std::map<std::pair<unsigned, unsigned>, machine::Instruction*> products;
        for (auto& i : block.instructions) {
            if (i.opcode != Op::Mul && i.opcode != Op::Umull && i.opcode != Op::Smull) continue;
            if (i.uses[0].kind != machine::RegisterKind::Virtual || i.uses[1].kind != machine::RegisterKind::Virtual ||
                i.uses[0].mode.bits != 32 || i.uses[1].mode.bits != 32) continue;
            auto& prior = products[std::minmax(i.uses[0].id, i.uses[1].id)];
            if (!prior) {
                prior = &i;
                continue;
            }
            if ((prior->opcode == Op::Mul) == (i.opcode == Op::Mul)) continue;
            auto& full = prior->opcode == Op::Mul ? i : *prior;
            if (uses[full.defs[0].id]) continue;
            const auto low = prior->opcode == Op::Mul ? prior->defs[0] : i.defs[0];
            prior->opcode = full.opcode;
            prior->defs = {low, full.defs[1]};
            prior = nullptr;
            i = {};
            changed = true;
        }
        for (auto& i : block.instructions) {
            if (i.opcode == Op::Mul && i.defs[0].kind == machine::RegisterKind::Virtual)
                low_products[i.defs[0].id] = &i;
            if (i.opcode != Op::Add || i.uses.size() != 2) continue;
            for (unsigned n : {0U, 1U}) {
                const auto x = i.uses[n];
                if (x.kind != machine::RegisterKind::Virtual || uses[x.id] != 1 || !low_products[x.id]) continue;
                const auto& mul = *low_products[x.id];
                const auto acc = i.uses[1 - n];
                i.opcode = Op::Mla;
                i.uses = {mul.uses[0], mul.uses[1], acc};
                i.operands = {mul.operands[0], mul.operands[1], register_operand(acc)};
                changed = true;
                break;
            }
        }
        for (const auto& i : block.instructions)
            if (i.opcode == Op::Mul && i.defs[0].kind == machine::RegisterKind::Virtual)
                low_products[i.defs[0].id] = nullptr;
        std::erase_if(block.instructions, [](const auto& i) {
            return i.kind == InstructionKind::Target && i.opcode.empty();
        });
    }
    return changed;
}

bool fold_offsets(machine::Function& f, bool updates, Encoding encoding) {
    const auto delta = [](const machine::Instruction& i) -> std::optional<unsigned> {
        if (i.opcode != Op::Add && i.opcode != Op::Sub) return {};
        const auto n = static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands.back()).value);
        return i.opcode == Op::Add ? n : -n;
    };
    const auto displaced = [](const machine::Instruction& i) {
        const auto base = i.may_store ? 1U : 0U;
        return memory(opcode(i.opcode)) && i.uses.size() == base + 1 &&
               i.operands.size() == base + 2 && std::holds_alternative<machine::ImmediateOperand>(i.operands.back());
    };
    bool changed = native::fold_word_offsets(f, delta, displaced, [&](const auto& i, auto n) {
        return encoding.displacement(opcode(i.opcode), n);
    });
    if (!updates) return changed;
    // End the old address's live range at its increment. This lets
    // allocation choose one register for the two cursor values.
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        for (std::size_t k = 1; k < code.size(); ++k) {
            auto& add = code[k - 1];
            auto& access = code[k];
            if (add.uses.size() != 1 || add.defs.size() != 1 ||
                add.uses[0].kind != machine::RegisterKind::Virtual ||
                add.defs[0].kind != machine::RegisterKind::Virtual || !delta(add) ||
                !displaced(access) || access.uses.back() != add.uses[0] ||
                (access.may_store && access.uses[0] == add.defs[0])) continue;
            std::swap(add, access);
            changed = true;
        }
    }
    return changed;
}

enum class Pass { Copies, Expressions, Products, Offsets, Operands, Dead, Tables, Flags };
using Stage = native::MachineStage;
constexpr native::MachinePassInfo passes[] = {
    {Pass::Copies, Stage::Canonicalization, "propagate-copies"},
    {Pass::Expressions, Stage::Canonicalization, "eliminate-redundant-expressions"},
    {Pass::Products, Stage::Canonicalization, "combine-products"},
    {Pass::Offsets, Stage::Canonicalization, "fold-address-offsets"},
    {Pass::Operands, Stage::Canonicalization, "fold-shifter-operands"},
    {Pass::Dead, Stage::Canonicalization, "eliminate-dead-machine-values"},
    {Pass::Tables, Stage::ControlFlow, "form-jump-tables"},
    {Pass::Flags, Stage::ControlFlow, "reuse-branch-flags"},
};
bool phi(const machine::Instruction& i) { return i.opcode == Op::Phi; }

// Move the branch's Z definition back to the operation producing the
// tested word. Neither carry chains nor other flag consumers may intervene.
bool branch_flags(machine::Function& f, Encoding encoding) {
    bool changed = false, folded_boolean = false;
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        if (code.size() < 3 || code.back().kind != InstructionKind::ConditionalBranch ||
            std::get<machine::ImmediateOperand>(code.back().operands[0]).value > Ne) continue;
        const auto& test = code[code.size() - 2];
        if (test.opcode == Op::Cmp) {
            if (test.uses.size() != 1 || std::get<machine::ImmediateOperand>(test.operands[1]).value) continue;
        } else if (test.opcode != Op::Tst || test.uses[0] != test.uses[1]) continue;
        const auto input = test.uses.front();
        if (input.kind != machine::RegisterKind::Virtual) continue;
        // A hint may widen a Boolean before testing it. Both copies
        // and masks retaining bit zero preserve 0 and 1 without writing
        // flags, so branch on the condition that produced the Boolean.
        auto value = input;
        auto pos = code.size() - 2;
        while (pos) {
            const auto& i = code[pos - 1];
            if (i.defs.size() != 1 || i.defs.front() != value || i.uses.size() != 1 ||
                i.uses.front().kind != machine::RegisterKind::Virtual) break;
            if (i.kind != InstructionKind::Copy &&
                !(i.opcode == Op::And && (std::get<machine::ImmediateOperand>(i.operands.back()).value & 1))) break;
            value = i.uses.front();
            --pos;
        }
        if (pos && code[pos - 1].opcode == Op::Boolean && code[pos - 1].defs.front() == value) {
            auto& condition = std::get<machine::ImmediateOperand>(code.back().operands[0]).value;
            const auto original = std::get<machine::ImmediateOperand>(code[pos - 1].operands.back()).value;
            condition = original ^ (condition == Eq);
            code.erase(code.end() - 2);
            folded_boolean = true;
            continue;
        }
        if (input.mode.bits != 32) continue;
        for (auto n = code.size() - 2; n; --n) {
            auto& i = code[n - 1];
            if (i.kind == InstructionKind::Call || i.opcode == Op::Builtin || i.opcode == Op::Phi ||
                !i.clobbers.empty() || std::ranges::find(i.uses, hard(apsr)) != i.uses.end() ||
                std::ranges::find(i.defs, hard(apsr)) != i.defs.end()) break;
            if (i.defs.size() != 1 || i.defs.front() != input) continue;
            // ADDW and SUBW have no flag-setting form.
            if ((i.opcode == Op::Add || i.opcode == Op::Sub) && i.uses.size() == 1 &&
                !encoding.modified(static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands[1]).value)))
                continue;
            switch (opcode(i.opcode)) {
            case Op::Sub: i.opcode = Op::Subs; break;
            case Op::Add: i.opcode = Op::Adds; break;
            case Op::And: i.opcode = Op::Ands; break;
            case Op::Orr: i.opcode = Op::Orrs; break;
            case Op::Eor: i.opcode = Op::Eors; break;
            case Op::Mov: i.opcode = Op::Movs; break;
            default: continue;
            }
            i.defs.push_back(hard(apsr));
            code.erase(code.end() - 2);
            changed = true;
            break;
        }
    }
    if (folded_boolean) (void)native::eliminate_dead_definitions(f, {}, true);
    return changed || folded_boolean;
}

void optimize(native::FunctionLowering& lowering) {
    const auto& options = lowering.options;
    native::MachineFunctionPassManager manager;
    const Encoding state(lowering.subtarget);
    manager.add(passes[0], [&](auto& f) { return options.cprop_registers && native::propagate_word_copies(f, Op::Phi); });
    manager.add(passes[1], [&](auto& f) {
        return options.machine_cse && native::eliminate_redundant_expressions(f, [](const auto& i) {
            const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
            return i.kind == InstructionKind::Target && !phi(i) && !i.has_side_effects && !i.may_load &&
                   !i.may_store && i.defs.size() == 1 && virt(i.defs.front()) && i.clobbers.empty() &&
                   std::ranges::all_of(i.uses, virt);
        });
    });
    manager.add(passes[2], [&](auto& f) {
        return options.machine_combine && options.register_allocation && !lowering.entity.naked && !state.t16 && combine_products(f);
    });
    manager.add(passes[3], [&](auto& f) {
        return options.combine_addresses && !lowering.entity.naked &&
               fold_offsets(f, !state.t16 && options.peephole2 && options.register_allocation, state);
    });
    manager.add(passes[4], [&](auto& f) {
        return options.machine_combine && options.register_allocation && !lowering.entity.naked &&
               !state.t16 && fold_operands(f, lowering.subtarget);
    });
    manager.add(passes[5], [&](auto& f) {
        return options.register_allocation && native::eliminate_dead_definitions(f, {}, true);
    });
    manager.add(passes[6], [&](auto& f) {
        if (!options.jump_tables || lowering.entity.naked) return false;
        native::JumpTablePolicy policy;
        policy.goal = options.optimize_for;
        policy.costs = costs(lowering.subtarget, options.optimize_for);
        policy.equality_branch = equality_branch;
        if (!state.thumb && policy.goal == OptimizationGoal::Speed) {
            policy.max_padded_entries_per_case = 2;
            policy.selector_maximum = [](const auto& block, auto key) -> std::optional<std::uint64_t> {
                for (const auto& i : block.instructions) {
                    if (i.defs.size() != 1 || i.defs.front() != key) continue;
                    if (i.opcode == Op::Uxtb || i.opcode == Op::Ldrb) return 255;
                    if (i.opcode == Op::And && i.uses.size() == 1 && i.operands.size() == 2)
                        if (const auto* mask = std::get_if<machine::ImmediateOperand>(&i.operands[1]))
                            return mask->value;
                }
                return {};
            };
        }
        policy.is_phi = phi;
        policy.is_addressable = [&](auto id) {
            return std::ranges::any_of(f.labels, [&](const auto& label) { return label.block == id; });
        };
        if (!native::form_jump_tables(f, policy)) return false;
        const auto count = f.blocks.size();
        for (std::size_t n = 0; n < count; ++n) {
            auto& block = f.blocks[n];
            if (block.instructions.empty()) continue;
            if (auto index = native::jump_table_index(block.instructions.back()))
                dispatch(f, lowering.module, block, *index, state, options.optimize_for);
        }
        return true;
    });
    manager.add(passes[7], [&](auto& f) {
        return options.machine_combine && options.compare_branch_fusion && !lowering.entity.naked &&
               !state.t16 && branch_flags(f, state);
    });
    (void)manager.run(lowering.selected.function, lowering.printer, lowering.diagnostics, phi);
}

native::InstructionConstraints constraints(const machine::Instruction& i) {
    native::InstructionConstraints result;
    // Before ARMv6, Rm must differ from the destination(s) of a multiply.
    if (i.opcode == Op::Mul || i.opcode == Op::Mla || i.opcode == Op::Smull || i.opcode == Op::Umull)
        for (auto d : i.defs) result.distinct.emplace_back(d, i.uses.front());
    if (i.opcode == Op::Atomic || i.opcode == Op::AtomicPair)
        for (auto d : i.defs) {
            for (auto u : i.uses) result.distinct.emplace_back(d, u);
            // The exclusive loop writes its status into IP before
            // the result registers have had their last use.
            result.distinct.emplace_back(d, hard(ip));
        }
    // The preparatory copy into Rd must preserve the field source.
    if (i.opcode == Op::Bfi) result.distinct.emplace_back(i.defs[0], i.uses[1]);
    if (i.opcode == Op::Divide)
        for (auto d : i.defs) result.distinct.emplace_back(d, i.uses[1]);
    for (auto tie : i.ties)
        for (unsigned n = 0; n < i.uses.size(); ++n)
            if (n != tie.use) result.distinct.emplace_back(i.defs[tie.definition], i.uses[n]);
    return result;
}

// Spills can push a slot beyond the immediate range of its access.
// Check the finished layout, including copies introduced by spilling.
bool frame_needs_ip(const machine::Function& f, Encoding encoding) {
    if (f.frame.program->target_stack_effects) return true;
    for (const auto& slot : f.stack_slots)
        if (!slot.elided && slot.name == "$phi.cycle" && *slot.frame_offset > 1020) return true;
    for (const auto& block : f.blocks) for (const auto& i : block.instructions) {
        if (i.opcode == Op::StackAddress) continue;
        for (const auto& operand : i.operands) {
            const auto* at = std::get_if<machine::StackSlotOperand>(&operand);
            if (!at) continue;
            const auto offset = static_cast<std::int64_t>(*f.stack_slots[at->slot.value].frame_offset) + at->offset;
            auto op = opcode(i.opcode);
            if (i.kind == InstructionKind::Copy) {
                const auto data = i.defs.empty() ? i.uses.front() : i.defs.front();
                const bool vfp = data.kind == machine::RegisterKind::Virtual
                    ? f.virtual_register_classes[data.id] == machine::VirtualRegisterClass::Floating : floating(data.id);
                op = vfp ? Op::Vldr : access(true, (data.mode.bits + 7U) / 8);
            }
            if (!encoding.displacement(op, offset)) return true;
        }
    }
    return false;
}

bool calling_dispatch(const machine::Function& f) {
    if (f.jump_tables.empty()) return false;
    native::DenseSet handlers(f.blocks.size());
    for (const auto& table : f.jump_tables)
        for (auto id : table.entries) handlers.insert(id.value);
    for (const auto& block : f.blocks) {
        if (!handlers.contains(block.id.value)) continue;
        for (const auto& i : block.instructions)
            if (i.kind == InstructionKind::Call && !i.must_tail && !i.tail_transfer) return true;
    }
    return false;
}

class Backend final : public native::FunctionBackend {
public:
    Backend() : FunctionBackend(facts()) {}
    std::string_view architecture() const override { return "arm"; }
    native::MachineNames machine_names() const override {
        return {mnemonic, [](machine::PhysicalRegisterId id, machine::IntegerMode mode) {
            return name(hard(id.value, mode.bits));
        }};
    }
    native::JumpTableCosts dispatch_costs(const Subtarget& cpu, const CompilerOptions& options, unsigned) const override {
        return costs(cpu, options.optimize_for);
    }
    void format_directives(std::string& text, const Subtarget& cpu) const override {
        // GNU ARM uses @ for comments and % for ELF directive arguments.
        for (std::size_t start = 0; start < text.size();) {
            const auto end = text.find('\n', start);
            const auto line = std::string_view(text).substr(start, end - start);
            const auto first = line.find_first_not_of(" \t");
            if (first != line.npos && (line.substr(first).starts_with(".section ") ||
                                       line.substr(first).starts_with(".type "))) {
                const auto at = line.find(",@");
                if (at != line.npos) text[start + at + 1] = '%';
            }
            if (end == text.npos) break;
            start = end + 1;
        }
        std::string prefix = ".syntax unified\n";
        prefix += Encoding(cpu).thumb ? ".thumb\n" : ".arm\n";
        if (cpu.has_feature("idiv")) prefix += ".arch_extension idiv\n";
        if (Encoding(cpu).vfp(cpu)) prefix += cpu.has_feature("vfpv3-d16") ? ".fpu vfpv3-d16\n" : ".fpu vfpv2\n";
        if (floating_arguments(cpu.abi_info())) prefix += ".eabi_attribute 28,1\n";
        text.insert(0, prefix);
    }
    bool validate_hir(const hir::Module& module, const Subtarget& cpu, const CompilerOptions& options,
                      Diagnostics& diagnostics) const override {
        if (cpu.object_format() != ObjectFormat::Elf) diagnostics.command_error("ARM code generation requires ELF");
        if (Encoding(cpu).thumb && !Encoding(cpu).t16 && !cpu.has_feature("v7-a"))
            diagnostics.command_error("-mthumb code generation requires ARMv7-A");
        if (options.position_independent) diagnostics.command_error("ARM position-independent code is unsupported");
        for (const auto& object : module.objects)
            if (object.is_thread_local) diagnostics.error(object.location, "ARM thread-local storage is unsupported");
        if (!Encoding(cpu).vfp(cpu)) {
            if (floating_arguments(cpu.abi_info()))
                diagnostics.command_error("ARM floating argument registers require VFP");
            else for (const auto& entity : module.functions) {
                const auto* abi = native::interfaces::abi_model(entity.abi, cpu.target());
                if (abi && floating_arguments(*abi))
                    diagnostics.error(entity.location, "ARM floating argument registers require VFP");
            }
        }
        validate_interfaces(module, cpu, diagnostics);
        return !diagnostics.errors();
    }

private:
    std::optional<native::SelectedFunction> select_function(const mir::ManagedFunction& f, const hir::Module& module,
        const Subtarget& cpu, const CompilerOptions& options, Diagnostics& diagnostics) const override {
        return arm::select(f, module, cpu, options, diagnostics);
    }
    native::RegisterFile register_file(const Subtarget& cpu, const CompilerOptions& opts, const AbiEntry& abi) const override {
        return arm::register_file(cpu, opts, abi);
    }
    std::span<const native::MachinePassInfo> selected_passes() const override { return passes; }
    std::optional<unsigned> lower_function(native::FunctionLowering& lowering) const override {
        auto& f = lowering.selected.function;
        const auto& options = lowering.options;
        const Encoding state(lowering.subtarget);
        optimize(lowering);
        native::widen_integer_registers(f);
        native::AllocationPolicy policy;
        policy.enabled = options.register_allocation || lowering.entity.naked;
        policy.track_fixed_operands = lowering.entity.naked;
        policy.coalesce_colored_copies = options.register_allocation;
        policy.is_phi = phi;
        policy.constraints = constraints;
        if (options.rematerialize) policy.is_rematerializable = [](const auto& i) {
            return i.opcode == Op::Literal || (i.opcode == Op::Mov && i.uses.empty());
        };
        const bool speed = options.optimize_for == OptimizationGoal::Speed;
        policy.keep_region_reloads = speed;
        // The state shared by the arms of a switch can stay live across
        // hundreds of instructions while being read on every iteration.
        policy.prioritize_spill_cost = options.register_allocation && !lowering.entity.naked && calling_dispatch(f);
        // A writeback can replace the increment only when its input
        // and result share a register. Keep this a preference so a
        // still-live old cursor needs no compensating copy.
        if (options.peephole2 && options.register_allocation) {
            std::vector<bool> bases(f.virtual_registers.size());
            for (const auto& block : f.blocks) for (const auto& i : block.instructions) {
                const auto op = opcode(i.opcode);
                if (op < Op::Ldr || op > Op::Strh || i.uses.size() != 1U + i.may_store ||
                    i.is_volatile_access || i.uses.back().kind != machine::RegisterKind::Virtual) continue;
                bases[i.uses.back().id] = true;
            }
            policy.preferred_uses = [bases = std::move(bases)](const auto& i) -> std::vector<std::size_t> {
                if ((i.opcode == Op::Add || i.opcode == Op::Sub) && i.uses.size() == 1 &&
                    i.uses[0].kind == machine::RegisterKind::Virtual && i.uses[0].id < bases.size() &&
                    bases[i.uses[0].id]) return {0};
                return {};
            };
            if (state.thumb && !state.t16 && !lowering.entity.naked)
                prefer_narrow(policy, f, options.optimize_for);
        }
        policy.call_split = [speed](const native::CallSplitCosts& c) {
            return speed ? c.use_weight + c.hottest_use >= 2 * c.call_weight : c.uses + 1 >= 2 * c.calls;
        };
        if (state.t16) constrain_thumb1(f, policy);
        auto& file = lowering.file;
        if (f.frame.dynamic_stack || f.frame.cfa_anchor_register) file.reserved.insert(fp);
        auto own = lowering.own;
        bool link = false, tail = false, read_link = false;
        for (auto& block : f.blocks) for (auto& i : block.instructions) {
            if (i.kind == InstructionKind::Call) {
                if (i.must_tail || i.tail_transfer) tail = true;
                else {
                    link = true;
                    // ARMv4T sets LR from PC before BX reads the target.
                    if (!lowering.subtarget.has_feature("v5te") &&
                        std::holds_alternative<machine::RegisterOperand>(i.operands.front())) {
                        using C = machine::OperandConstraint;
                        i.constraints.push_back({C::Role::Use, 0, C::Kind::Subset, 0, {}});
                    }
                }
            }
            if (std::ranges::find(i.uses, hard(lr)) != i.uses.end()) read_link = true;
        }
        if (state.t16 && !lowering.entity.naked && !f.frame.dynamic_stack && !link && !tail &&
            !register_reserved(lowering.subtarget.target(), options, lowering.abi, "r12")) {
            // Only a leaf can keep a spill in IP. On older cores a
            // flag-preserving low move also needs a high temporary.
            bool bridge = false;
            if (!state.low_move) machine::for_each_instruction(f, [&](const auto& i) {
                bridge |= std::ranges::find(i.uses, hard(apsr)) != i.uses.end();
            });
            if (!bridge) file.reserved.erase(ip);
        }
        if (lowering.entity.naked) file.reserved.insert(ip);
        else if (!state.t16 && options.register_allocation && !read_link && (link || !tail) &&
                 !register_reserved(lowering.subtarget.target(), options, lowering.abi, "r14")) {
            file.reserved.erase(lr);
            // A leaf must pay for saving the link if it uses this color.
            if (!link) own.preserved_bits[lr] = 32;
        }
        native::place_implicit_defs(f, phi);
        auto original = lowering.selected;
        for (;;) {
            if (!native::allocate_registers(f, file, own, policy, lowering.diagnostics).valid) return {};
            reserve_exchange_slot(f, file, own);
            if (state.t16 && options.register_allocation && !lowering.entity.naked) thumb_homes(f, file);
            lowering.printer.print(native::MachinePoint::Allocation, f);
            if (!arm::frame(lowering)) return {};
            if (state.t16 || file.reserved.contains(ip) || !frame_needs_ip(f, Encoding(lowering.subtarget))) break;
            file.reserved.insert(ip);
            lowering.selected = std::move(original);
        }
        return 32;
    }
    bool finalize_machine(machine::Module& module, const hir::Module& hir, const Subtarget& cpu,
                          const CompilerOptions& options, Diagnostics& diagnostics) const override {
        if (!machine::verify(module, diagnostics)) return false;
        for (auto& f : module.functions) {
            const auto& abi = *native::interfaces::abi_model(f.abi, cpu.target());
            auto file = register_file(cpu, options, abi);
            if (Encoding(cpu).t16) {
                if (std::ranges::find(f.virtual_register_homes, machine::PhysicalRegisterId{ip}) != f.virtual_register_homes.end())
                    file.reserved.erase(ip);
            } else if (hir.function(f.source).naked || frame_needs_ip(f, Encoding(cpu))) file.reserved.insert(ip);
            if (std::ranges::any_of(f.callee_saved_registers, [](auto r) { return r.value == lr; }) &&
                !register_reserved(cpu.target(), options, abi, "r14")) file.reserved.erase(lr);
            if (!finish_allocation(f, file, hir.function(f.source), abi, hir, cpu, options, diagnostics, fp,
                                   Op::Eor, constraints)) return false;
            if (options.register_allocation && options.reorder_blocks) {
                (void)native::thread_jumps(f);
                (void)native::schedule_block_layout(f, options.optimize_for);
            }
            native::settle_resolved_locations(f);
            native::physicalize_registers(f);
            final_words(f, cpu, options, diagnostics);
        }
        return !diagnostics.errors();
    }
    bool verify_machine(const machine::Module& module, const Subtarget& cpu, const CompilerOptions&,
                        Diagnostics& diagnostics) const override {
        const Encoding encoding(cpu);
        for (const auto& f : module.functions) {
            if (!f.frame.finalized || !f.frame.program || f.frame.program->stack_pointer != hard(sp))
                diagnostics.error(f.location, "ARM frame must use r13");
            if (encoding.t16) verify_thumb1(f, diagnostics);
            else if (encoding.thumb) verify_thumb(f, diagnostics);
            for (const auto& block : f.blocks) for (const auto& i : block.instructions) {
                const auto op = opcode(i.opcode);
                if (op == Op::Rsc && !encoding.reverse_carry())
                    diagnostics.error(i.location, "reverse carry requires A32");
                if (!memory(op)) continue;
                const auto n = i.may_store ? 2U : 1U;
                const auto* offset = std::get_if<machine::ImmediateOperand>(&i.operands[n]);
                const auto last = std::get_if<machine::ImmediateOperand>(&i.operands.back());
                const auto value = last ? static_cast<std::int64_t>(last->value) : 0;
                const bool stack = std::get<machine::RegisterOperand>(i.operands[n - 1]).value.id == sp;
                const bool valid = !offset ? encoding.index(op, static_cast<unsigned>(value)) :
                                   n + 1 == i.operands.size() ? (stack ? encoding.sp_offset(op, value) : encoding.displacement(op, value)) :
                                   encoding.update(op, value);
                if (!valid) diagnostics.error(i.location, "invalid ARM addressing mode for the execution state");
            }
        }
        return !diagnostics.errors();
    }
    mir::ManagedAssembly emit_machine_assembly(machine::Module& module, const mir::ManagedModule&,
        const hir::Module& hir, const Subtarget& cpu, const CompilerOptions& options, Diagnostics& diagnostics) const override {
        return emit(module, hir, cpu, options, diagnostics, nullptr);
    }
    mir::ManagedAssembly emit_machine_assembly_with_debug(machine::Module& module, const mir::ManagedModule&,
        const hir::Module& hir, const Subtarget& cpu, const CompilerOptions& options,
        native::DebugInfo& debug, Diagnostics& diagnostics) const override {
        return emit(module, hir, cpu, options, diagnostics, &debug);
    }
};

} // namespace

const TargetBackend& backend() {
    static const Backend result;
    return result;
}

} // namespace cross::arm
