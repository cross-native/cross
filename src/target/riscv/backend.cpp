// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/riscv/backend.hpp"

#include "backend/native/call_interfaces.hpp"
#include "backend/native/control_flow.hpp"
#include "backend/native/known_bits.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/variable_locations.hpp"
#include "backend/native/word_offsets.hpp"
#include "middle/known_extension.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/riscv/emission.hpp"
#include "target/riscv/machine.hpp"

namespace cross::riscv {
namespace {

using native::KnownBits;

bool simplify_extensions(machine::Function& f, unsigned width) {
    const auto immediate = [](const auto& i) {
        return std::get<machine::ImmediateOperand>(i.operands.back()).value;
    };
    const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
    const auto known = native::known_bits(f, Opcode::Phi, [&](const auto& i, const auto& inputs) -> KnownBits {
        const auto source = [&] {
            return !i.uses.empty() && virt(i.uses[0]) ? inputs[i.uses[0].id] : KnownBits{};
        };
        if (native::plain_copy(i)) return source();
        const auto zero = [](unsigned n) { return KnownBits{n, std::min(n + 1, 64U)}; };
        switch (decode(i.opcode)) {
        case Opcode::Constant: {
            const auto bits = machine::KnownExtension::constant(immediate(i));
            return {bits.zero, bits.sign};
        }
        case Opcode::Andi:
            return zero(std::min(source().zero, static_cast<unsigned>(std::bit_width(immediate(i)))));
        case Opcode::And: case Opcode::Or: case Opcode::Xor: {
            if (i.uses.size() != 2 || !virt(i.uses[1])) return {};
            const auto a = source().zero, b = inputs[i.uses[1].id].zero;
            return zero(i.opcode == Opcode::And ? std::min(a, b) : std::max(a, b));
        }
        case Opcode::Lbu: return zero(8);
        case Opcode::Lhu: case Opcode::Zexth: return zero(16);
        case Opcode::Lwu: return zero(32);
        case Opcode::Lb: case Opcode::Sextb: return {64, 8};
        case Opcode::Lh: case Opcode::Sexth: return {64, 16};
        case Opcode::Lw: case Opcode::Addiw: case Opcode::Addw: case Opcode::Subw:
        case Opcode::Mulw: case Opcode::Sllw: case Opcode::Slliw: return {64, 32};
        case Opcode::Srli: return zero(width - static_cast<unsigned>(immediate(i)));
        case Opcode::Srai: return {64, width - static_cast<unsigned>(immediate(i))};
        case Opcode::Slt: case Opcode::Sltu: case Opcode::Slti: case Opcode::Sltiu:
        case Opcode::FeqS: case Opcode::FeqD: case Opcode::FltS: case Opcode::FltD:
        case Opcode::FleS: case Opcode::FleD: return zero(1);
        default: return {};
        }
    });
    std::vector<const machine::Instruction*> left(f.virtual_registers.size());
    for (const auto& block : f.blocks) for (const auto& i : block.instructions)
        if (i.opcode == Opcode::Slli && virt(i.defs.front()) && !i.uses.empty() && virt(i.uses.front()))
            left[i.defs.front().id] = &i;

    bool changed = false;
    for (auto& block : f.blocks) for (auto& i : block.instructions) {
        if (i.uses.size() != 1 || !virt(i.uses.front()) || i.defs.size() != 1 || !virt(i.defs.front())) continue;
        const auto from = i.uses.front().id;
        switch (decode(i.opcode)) {
        case Opcode::Andi:
            if (known[from].zero > static_cast<unsigned>(std::countr_one(immediate(i)))) continue;
            break;
        case Opcode::Sextb: if (known[from].sign > 8) continue; break;
        case Opcode::Sexth: if (known[from].sign > 16) continue; break;
        case Opcode::Zexth: if (known[from].zero > 16) continue; break;
        case Opcode::Adduw:
            if (known[from].zero > 32 || std::get<machine::RegisterOperand>(i.operands[1]).value.id != 0) continue;
            break;
        case Opcode::Addiw: if (immediate(i) || known[from].sign > 32) continue; break;
        case Opcode::Srai: case Opcode::Srli: {
            const auto* up = left[from];
            if (!up || immediate(*up) != immediate(i)) continue;
            const auto r = up->uses.front();
            const auto bits = i.opcode == Opcode::Srai ? known[r.id].sign : known[r.id].zero;
            if (bits > width - immediate(i)) continue;
            i.uses = {r};
            break;
        }
        default: continue;
        }
        native::replace_with_copy(i);
        changed = true;
    }
    return changed;
}

// A branch on the truth of a comparison can use the original inputs.
// The hard zero register is immutable, unlike an ABI argument register.
bool fold_branches(machine::Function& f) {
    const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
    std::vector<const machine::Instruction*> defs(f.virtual_registers.size());
    for (const auto& b : f.blocks) for (const auto& i : b.instructions)
        if (i.defs.size() == 1 && virt(i.defs[0])) defs[i.defs[0].id] = &i;
    bool changed = false;
    for (auto& b : f.blocks) {
        if (b.instructions.empty()) continue;
        auto& i = b.instructions.back();
        if (i.kind != machine::InstructionKind::ConditionalBranch || i.uses.size() != 1 || !virt(i.uses[0])) continue;
        auto& test = std::get<machine::ImmediateOperand>(i.operands[0]).value;
        if (test != Eq && test != Ne) continue;
        const auto* compare = defs[i.uses[0].id];
        // Copies can change the machine mode of a boolean. Both modes
        // preserve zero and one.
        while (compare && native::plain_copy(*compare) && virt(compare->uses.front()))
            compare = defs[compare->uses.front().id];
        if (!compare || compare->uses.empty()) continue;
        auto a = compare->uses.front();
        auto c = native::hard_register(0, a.mode.bits);
        const auto op = decode(compare->opcode);
        if (op == Opcode::Sltiu && std::get<machine::ImmediateOperand>(compare->operands.back()).value == 1) {
            if (!virt(a)) continue;
            test ^= 1;
        } else if (op == Opcode::Slt || op == Opcode::Sltu || op == Opcode::Xor) {
            if (op == Opcode::Xor && compare->defs.front() != i.uses.front()) continue;
            a = std::get<machine::RegisterOperand>(compare->operands[0]).value;
            c = std::get<machine::RegisterOperand>(compare->operands[1]).value;
            if ((!virt(a) && a.id != 0) || (!virt(c) && c.id != 0)) continue;
            if (op == Opcode::Sltu && !virt(a)) std::swap(a, c);
            else if (op != Opcode::Xor) test = (op == Opcode::Slt ? Lt : Ltu) + (test == Eq);
        } else continue;
        i.uses.clear();
        if (virt(a)) i.uses.push_back(a);
        if (virt(c)) i.uses.push_back(c);
        i.operands[1] = native::register_operand(a);
        i.operands[2] = native::register_operand(c);
        changed = true;
    }
    return changed;
}

bool materialization(const machine::Instruction& i) {
    return i.opcode == Opcode::Constant || i.opcode == Opcode::Address || i.opcode == Opcode::High;
}

bool phi(const machine::Instruction& i) { return i.opcode == Opcode::Phi; }

bool virtual_inputs(const machine::Instruction& i) {
    return std::ranges::all_of(i.uses, [](auto r) { return r.kind == machine::RegisterKind::Virtual; });
}

template<class Word>
bool fold_offsets(machine::Function& f) {
    const auto displaced = [](const auto& i) {
        const unsigned base = i.may_store ? 1 : 0;
        return memory(decode(i.opcode)) && i.uses.size() == base + 1 && i.operands.size() == base + 2 &&
               std::holds_alternative<machine::ImmediateOperand>(i.operands.back());
    };
    const auto delta = [](const auto& i) -> std::optional<Word> {
        if (i.opcode != Opcode::Addi) return {};
        return static_cast<Word>(std::get<machine::ImmediateOperand>(i.operands.back()).value);
    };
    bool changed = native::fold_word_offsets<Word>(f, delta, displaced, [](const auto&, auto n) { return fits(n); });
    // A local already has a base and displacement. Keep the slot visible
    // until frame placement, which can split an out-of-range offset.
    std::vector<std::optional<machine::StackSlotOperand>> slots(f.virtual_registers.size());
    for (auto& block : f.blocks) for (auto& i : block.instructions) {
        if (i.opcode == Opcode::StackAddress && i.uses.empty() &&
            i.defs.front().kind == machine::RegisterKind::Virtual)
            slots[i.defs.front().id] = std::get<machine::StackSlotOperand>(i.operands.front());
        if (!displaced(i)) continue;
        const auto base = i.uses.back();
        if (base.kind != machine::RegisterKind::Virtual || !slots[base.id]) continue;
        auto slot = *slots[base.id];
        const auto n = std::int64_t(slot.offset) + std::int64_t(std::get<machine::ImmediateOperand>(i.operands.back()).value);
        if (n < 0 || n > INT32_MAX) continue;
        slot.offset = static_cast<std::int32_t>(n);
        i.uses.pop_back();
        i.operands.pop_back();
        i.operands.back() = slot;
        changed = true;
    }
    return changed;
}

bool fold_transfers(machine::Function& f) {
    using Op = Opcode;
    const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
    std::vector<machine::Instruction*> defs(f.virtual_registers.size());
    std::vector<unsigned> uses(defs.size());
    for (auto& b : f.blocks) for (auto& i : b.instructions) {
        if (i.defs.size() == 1 && virt(i.defs.front())) defs[i.defs.front().id] = &i;
        for (auto r : i.uses) if (virt(r)) ++uses[r.id];
    }
    bool changed = false;
    std::vector<bool> removed(defs.size());
    for (auto& b : f.blocks) for (auto& i : b.instructions) {
        if (i.uses.empty() || !virt(i.uses.front())) continue;
        const auto id = i.uses.front().id;
        const auto* from = defs[id];
        if (!from) continue;
        const auto op = decode(i.opcode);
        const auto source = decode(from->opcode);
        if (i.may_store && from->uses.size() == 1 && virt(from->uses.front())) {
            if (op == Op::Sw && source == Op::FmvXW) i.opcode = Op::Fsw;
            else if (op == Op::Sd && source == Op::FmvXD) i.opcode = Op::Fsd;
            else if (op == Op::Fsw && source == Op::FmvWX) i.opcode = Op::Sw;
            else if (op == Op::Fsd && source == Op::FmvDX) i.opcode = Op::Sd;
            else continue;
            i.uses.front() = from->uses.front();
            ++uses[i.uses.front().id];
            i.operands.front() = native::register_operand(i.uses.front());
            changed = true;
            continue;
        }
        // Keep the load at its original point, including volatile accesses.
        // FMV.X.W sign extends on RV64, just as LW does.
        if (uses[id] != 1 || i.defs.size() != 1 || !virt(i.defs.front())) continue;
        Op load;
        if (op == Op::FmvWX && (source == Op::Lw || source == Op::Lwu)) load = Op::Flw;
        else if (op == Op::FmvDX && source == Op::Ld) load = Op::Fld;
        else if (op == Op::FmvXW && source == Op::Flw) load = Op::Lw;
        else if (op == Op::FmvXD && source == Op::Fld) load = Op::Ld;
        else continue;
        defs[id]->opcode = load;
        defs[id]->defs.front() = i.defs.front();
        defs[i.defs.front().id] = defs[id];
        removed[id] = true;
        changed = true;
    }
    if (changed) {
        native::discard_debug_values(f, removed);
        for (auto& b : f.blocks) std::erase_if(b.instructions, [&](const auto& i) {
            return i.uses.size() == 1 && virt(i.uses.front()) && removed[i.uses.front().id];
        });
    }
    return changed;
}

bool hoist(native::FunctionLowering& lowering) {
    auto& f = lowering.selected.function;
    native::LoopConstantPolicy policy;
    policy.is_constant = materialization;
    policy.is_phi = phi;
    policy.bank = [&](machine::Register r) -> std::optional<unsigned> {
        if (r.kind != machine::RegisterKind::Virtual) return {};
        return f.virtual_register_classes[r.id] == machine::VirtualRegisterClass::Floating ? 1U : 0U;
    };
    for (const auto& bank : lowering.file.classes) {
        unsigned colors = 0;
        for (const auto color : bank.order) if (lowering.file.available(color)) ++colors;
        policy.colors.push_back(colors);
        policy.capacity.push_back(colors > 3 ? colors - 3 : 0);
    }
    policy.prioritize_latch = true;
    policy.price_backedges = true;
    return native::hoist_loop_constants(f, policy);
}

enum class Pass { Copies, Extensions, Offsets, Transfers, Expressions, Loads, Branches, Dead, Constants };
using Stage = native::MachineStage;
constexpr native::MachinePassInfo passes[] = {
    {Pass::Copies, Stage::Canonicalization, "propagate-copies"},
    {Pass::Extensions, Stage::Canonicalization, "simplify-extensions"},
    {Pass::Offsets, Stage::Canonicalization, "fold-address-offsets"},
    {Pass::Transfers, Stage::Canonicalization, "fold-floating-transfers"},
    {Pass::Expressions, Stage::Canonicalization, "eliminate-redundant-expressions"},
    {Pass::Loads, Stage::Canonicalization, "eliminate-redundant-loads"},
    {Pass::Branches, Stage::Canonicalization, "fold-comparison-branches"},
    {Pass::Dead, Stage::Canonicalization, "eliminate-dead-machine-values"},
    {Pass::Constants, Stage::ControlFlow, "hoist-loop-constants"},
};

void optimize(native::FunctionLowering& lowering) {
    const auto& options = lowering.options;
    const bool enabled = options.register_allocation && !lowering.entity.naked;
    const auto bits = lowering.module.address_bits;
    native::MachineFunctionPassManager manager;
    // A naked function has few registers at any level: see its offsets below.
    manager.add(passes[0], [&](auto& f) {
        return (options.cprop_registers || lowering.entity.naked) && native::propagate_word_copies(f, Opcode::Phi);
    });
    manager.add(passes[1], [&](auto& f) {
        if (!enabled || !options.cprop_registers || !simplify_extensions(f, bits)) return false;
        (void)native::propagate_word_copies(f, Opcode::Phi);
        return true;
    });
    manager.add(passes[2], [&](auto& f) {
        return (lowering.entity.naked || (enabled && options.combine_addresses)) &&
            (bits == 64 ? fold_offsets<std::uint64_t>(f) : fold_offsets<std::uint32_t>(f));
    });
    manager.add(passes[3], [&](auto& f) {
        return enabled && options.cprop_registers && lowering.subtarget.has_feature("f") && fold_transfers(f);
    });
    manager.add(passes[4], [&](auto& f) {
        return enabled && options.machine_cse && native::eliminate_redundant_expressions(f, [](const auto& i) {
            const auto op = decode(i.opcode);
            // Calls can return different words through the same register.
            return ((op >= Opcode::Add && op <= Opcode::FmvDX) || op == Opcode::Low || materialization(i)) &&
                   virtual_inputs(i);
        });
    });
    manager.add(passes[5], [&](auto& f) {
        return enabled && options.machine_load_cse && native::eliminate_redundant_loads(f, [](const auto& i) {
            return memory(decode(i.opcode)) && !i.is_volatile_access && virtual_inputs(i);
        });
    });
    manager.add(passes[6], [&](auto& f) {
        return enabled && options.machine_combine && fold_branches(f);
    });
    manager.add(passes[7], [&](auto& f) {
        return options.register_allocation && native::eliminate_dead_definitions(f, {}, true);
    });
    manager.add(passes[8], [&](auto&) {
        return enabled && options.move_loop_invariants && options.optimize_for == OptimizationGoal::Speed &&
               hoist(lowering);
    });
    (void)manager.run(lowering.selected.function, lowering.printer, lowering.diagnostics, phi);
}

native::InstructionConstraints constraints(const machine::Instruction& i) {
    native::InstructionConstraints result;
    // A truncation can leave high bits in a register that will not
    // survive a spill of the narrower result.
    result.same_bits = i.kind == machine::InstructionKind::Copy && !i.may_load && !i.may_store &&
        i.defs.size() == 1 && i.uses.size() == 1 && i.defs[0].mode == i.uses[0].mode &&
        i.defs[0].kind == machine::RegisterKind::Virtual && i.uses[0].kind == machine::RegisterKind::Virtual;
    if (i.opcode == Opcode::SoftMultiply || i.opcode == Opcode::SoftDivide || i.opcode == Opcode::Atomic)
        for (auto d : i.defs) for (auto u : i.uses) result.distinct.emplace_back(d, u);
    return result;
}

void share_tails(machine::Function& f, bool speed) {
    using Kind = machine::InstructionKind;
    native::CrossjumpPolicy policy;
    policy.is_phi = phi;
    policy.condition_is_pure = [](const auto&) { return false; };
    bool sibling = false;
    machine::for_each_instruction(f, [&](const auto& i) { sibling |= i.must_tail || i.tail_transfer; });
    policy.eligible = [sibling](const auto& i) {
        return i.kind != Kind::Scratch && i.kind != Kind::ConditionalBranch && i.kind != Kind::Call &&
               i.opcode != Opcode::Builtin && !(sibling && i.kind == Kind::Return);
    };
    policy.instruction_cost = [](const auto& i) { return i.kind == Kind::Branch ? 0U : 1U; };
    if (speed) native::share_rare_tails(policy, f);
    const unsigned leave = f.frame.program ? static_cast<unsigned>(f.frame.program->epilogue.size()) : 0;
    (void)native::crossjump_final_tails(f, std::move(policy), machine::framed_blocks(f), leave);
}

class Backend final : public native::FunctionBackend {
public:
    Backend() : FunctionBackend(facts(0)) {}
    std::string_view architecture() const override { return "riscv"; }
    native::MachineNames machine_names() const override {
        return {mnemonic, [](machine::PhysicalRegisterId id, machine::IntegerMode) { return reg_name(id.value); }};
    }
    native::JumpTableCosts dispatch_costs(const Subtarget&, const CompilerOptions& options, unsigned bits) const override {
        return table_costs(bits, options);
    }
    bool validate_hir(const hir::Module& module, const Subtarget& cpu, const CompilerOptions& options,
                      Diagnostics& diagnostics) const override {
        const auto unsupported = [](const AbiEntry& abi, const Subtarget& processor) -> std::string_view {
            if (abi.elf_abi_tag == "single" && !processor.has_feature("f"))
                return "the single-float ABI requires the F extension";
            if (abi.elf_abi_tag == "double" && !processor.has_feature("d"))
                return "the double-float ABI requires the D extension";
            if (processor.has_feature("e") && !abi.no_caller && abi.interrupt.empty() && abi.elf_abi_tag != "embedded")
                return "the reduced RISC-V register set requires the ilp32e ABI";
            return {};
        };
        if (const auto reason = unsupported(cpu.abi_info(), cpu); !reason.empty()) {
            diagnostics.command_error(std::string(reason));
            return false;
        }
        for (const auto& f : module.functions) {
            const auto* abi = native::interfaces::abi_model(f.abi, cpu.target());
            if (!abi) continue;
            if (const auto reason = unsupported(*abi, f.processor(cpu)); !reason.empty())
                diagnostics.error(f.location, std::string(reason));
        }
        native::check_data_base_registers(module, cpu, options, diagnostics);
        validate_interfaces(module, cpu, diagnostics);
        return diagnostics.errors() == 0;
    }

private:
    std::optional<native::SelectedFunction> select_function(const mir::ManagedFunction& function,
        const hir::Module& module, const Subtarget& cpu, const CompilerOptions& options, Diagnostics& d) const override {
        return riscv::select(function, module, cpu, options, d);
    }
    native::RegisterFile register_file(const Subtarget& cpu, const CompilerOptions& options,
                                       const AbiEntry& abi) const override {
        return registers(cpu, options, abi);
    }
    std::span<const native::MachinePassInfo> selected_passes() const override { return passes; }
    std::optional<unsigned> lower_function(native::FunctionLowering& lowering) const override {
        const auto& options = lowering.options;
        auto& f = lowering.selected.function;
        native::widen_integer_registers(f);
        optimize(lowering);
        native::AllocationPolicy policy;
        policy.enabled = options.register_allocation || lowering.entity.naked;
        policy.track_fixed_operands = policy.read_bound_registers = lowering.entity.naked;
        policy.coalesce_colored_copies = options.register_allocation;
        policy.leave_wanted_registers = options.register_allocation;
        if (options.register_allocation && !lowering.entity.naked) {
            const bool speed = options.optimize_for == OptimizationGoal::Speed;
            const bool size = options.optimize_for == OptimizationGoal::Size ||
                              options.optimize_for == OptimizationGoal::MinimumSize;
            policy.price_loop_phi_copies = speed && options.cprop_registers;
            policy.price_loop_spills = speed;
            policy.split_reload_regions = speed;
            policy.schedule_reloads = speed && options.schedule_insns2;
            policy.loop_constants = options.move_loop_invariants;
            policy.prioritize_dispatch_base = speed;
            policy.prioritize_spill_cost = !f.jump_tables.empty();
            policy.keep_region_reloads = speed || (size && options.peephole2);
            if (speed) policy.lending_phi = Opcode::Phi;
            policy.fewer_saves = size;
            policy.exchange = size ? native::AllocationPolicy::Exchange::Size : native::AllocationPolicy::Exchange::Speed;
            policy.call_split = [speed](const native::CallSplitCosts& c) {
                return speed ? c.use_weight + c.hottest_use >= 2 * c.call_weight : c.uses + 1 >= 2 * c.calls;
            };
            if (size && lowering.subtarget.has_feature("zca"))
                policy.preferred_uses = [](const auto& i) -> std::vector<std::size_t> {
                    switch (decode(i.opcode)) {
                    case Opcode::Add: case Opcode::Addw: case Opcode::And: case Opcode::Or: case Opcode::Xor:
                        return {0, 1};
                    case Opcode::Addi: case Opcode::Addiw: case Opcode::Sub: case Opcode::Subw:
                    case Opcode::Andi: case Opcode::Slli: case Opcode::Srli: case Opcode::Srai:
                        return {0};
                    default: return {};
                    }
                };
        }
        policy.is_phi = phi;
        policy.constraints = constraints;
        if (options.rematerialize) policy.is_rematerializable = materialization;
        native::place_implicit_defs(f, policy.is_phi);
        if (!allocate(lowering, policy)) return {};
        if (options.machine_cse && options.register_allocation && !lowering.entity.naked && !f.calls_returns_twice)
            (void)native::reuse_held_constants(f, {
                [](const auto& i) { return materialization(i) || i.opcode == Opcode::StackAddress; },
                policy.is_phi,
                [&](machine::Register r, const auto& visit) {
                    if (r.kind == machine::RegisterKind::Physical) visit(r.id);
                    else if (const auto id = machine::storage_register(f, r.id)) visit(id->value);
                }});
        return lowering.module.address_bits;
    }

    bool allocate(native::FunctionLowering& lowering, const native::AllocationPolicy& policy) const {
        auto& selected = lowering.selected;
        auto& f = selected.function;
        auto& file = lowering.file;
        auto busy = file.reserved;
        machine::for_each_instruction(f, [&](const auto& i) {
            // An entry has no preserved inputs. Its base only has to
            // survive the instructions and calls in the body.
            if (lowering.abi.no_caller)
                for (const auto r : i.clobbers) busy.insert(r.id);
            for (const auto* list : {&i.defs, &i.uses}) for (const auto r : *list)
                if (r.kind == machine::RegisterKind::Physical) busy.insert(r.id);
        });
        if (f.frame.dynamic_stack || f.frame.cfa_anchor_register) {
            unsigned id = fp;
            while (id < 32 && (busy.contains(id) || (!lowering.abi.no_caller && !lowering.own.preserved_bits[id]))) ++id;
            if (id == 32) {
                lowering.diagnostics.error(f.location, "no available RISC-V frame pointer");
                return false;
            }
            f.frame.cfa_anchor_register = machine::PhysicalRegisterId{id};
            file.reserved.insert(id);
        }
        auto original = selected;
        for (;;) {
            if (!native::allocate_registers(f, file, lowering.own, policy, lowering.diagnostics).valid) return false;
            reserve_exchange_slot(f, file, lowering.own);
            bool scratch{};
            if (!plan_frame(lowering, scratch)) return false;
            if (!scratch || f.expansion_registers) break;
            unsigned id = 5;
            while (id < 32 && (busy.contains(id) || lowering.own.preserved_bits[id])) ++id;
            // Interrupt entry saves ra above the ordinary frame.
            if (!lowering.abi.interrupt.empty()) id = ra;
            if (id == 32) {
                lowering.diagnostics.error(f.location, "no temporary for a large RISC-V frame");
                return false;
            }
            selected = std::move(original);
            file.reserved.insert(id);
            file.home_address = id;
            f.expansion_registers.emplace().front().value = id;
        }
        lowering.printer.print(native::MachinePoint::Allocation, f);
        return true;
    }

    bool finalize_machine(machine::Module& module, const hir::Module& hir_module,
                          const Subtarget& base_cpu, const CompilerOptions& options, Diagnostics& d) const override {
        if (!machine::verify(module, d)) return false;
        for (auto& f : module.functions) {
            const auto& entity = hir_module.function(f.source);
            const auto& cpu = entity.processor(base_cpu);
            const auto* abi = native::interfaces::abi_model(f.abi, cpu.target());
            auto file = registers(cpu, options, *abi);
            if (f.expansion_registers) {
                const auto scratch = f.expansion_registers->front().value;
                file.home_address = scratch;
                file.reserved.insert(scratch);
            }
            if (!finish_allocation(f, file, entity, *abi, hir_module, cpu, options, d, base(f), Opcode::Xor,
                                   constraints)) return false;
            const bool enabled = options.register_allocation && !entity.naked;
            const bool speed = options.optimize_for == OptimizationGoal::Speed;
            if (enabled && options.reorder_blocks) {
                (void)native::thread_jumps(f);
                (void)native::schedule_block_layout(f, options.optimize_for);
                constexpr native::BranchTests tests{[](const machine::Instruction&) { return false; },
                    [](machine::Instruction& i) { std::get<machine::ImmediateOperand>(i.operands[0]).value ^= 1; }};
                native::improve_fallthroughs(f, speed, tests);
            }
            native::settle_resolved_locations(f);
            native::physicalize_registers(f);
            if (enabled && options.cprop_registers) {
                const auto copy = [](const auto& i) {
                    return native::plain_copy(i) && i.clobbers.empty() && i.defs[0].id < 32 && i.uses[0].id < 32;
                };
                const auto barrier = [](const auto& i) {
                    return i.kind == machine::InstructionKind::Call || i.opcode == Opcode::Builtin ||
                           i.opcode == Opcode::RecordCopyLoop;
                };
                native::elide_redundant_physical_copies(f, {32, copy, barrier});
            }
            if (enabled && options.crossjumping) share_tails(f, speed);
            if (options.reorder_blocks && !entity.naked) {
                if (speed) native::gain_fallthroughs(f);
                else (void)native::compact_fallthroughs(f);
            }
            final_words(f, facts(hir_module.address_bits, cpu.has_feature("e")), options.debug_info.has_value(), d);
            if (speed && enabled && options.schedule_insns2)
                schedule_words(f, cpu, options.floating_environment == floating::Environment{});
            relax_branches(f);
        }
        return d.errors() == 0;
    }
    mir::ManagedAssembly emit_machine_assembly(machine::Module& machine_module,
                                               const mir::ManagedModule&,
                                               const hir::Module& hir_module,
                                               const Subtarget& subtarget,
                                               const CompilerOptions& options,
                                               Diagnostics& diagnostics) const override {
        return emit_assembly(machine_module, hir_module, subtarget, options, diagnostics, nullptr);
    }

    mir::ManagedAssembly emit_machine_assembly_with_debug(
        machine::Module& machine_module, const mir::ManagedModule&,
        const hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options, native::DebugInfo& debug,
        Diagnostics& diagnostics) const override {
        return emit_assembly(machine_module, hir_module, subtarget, options, diagnostics, &debug);
    }
};

} // namespace

const TargetBackend& backend() {
    static const Backend result;
    return result;
}

} // namespace cross::riscv
