// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/backend.hpp"

#include "backend/native/control_flow.hpp"
#include "backend/native/function_backend.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/preservation.hpp"
#include "common/options.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_transform.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/aarch64/abi.hpp"
#include "target/aarch64/emission.hpp"
#include "target/aarch64/final_words.hpp"
#include "target/aarch64/frame.hpp"
#include "target/aarch64/instructions.hpp"
#include "target/aarch64/jump_tables.hpp"
#include "target/aarch64/machine.hpp"
#include "target/aarch64/passes.hpp"
#include "target/aarch64/selection.hpp"
#include "target/aarch64/relaxation.hpp"
#include "target/aarch64/schedule.hpp"
#include "backend/native/partition.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/register_verifier.hpp"
#include "backend/native/variable_locations.hpp"
#include "target/backend.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cross::aarch64 {
namespace {

// The copy is an ordinary fallthrough block of physical words. Relaxation
// must see its size, and may still need to expand the branch around it.
void duplicate_dispatch(machine::Function& function, const Subtarget& subtarget,
                        const CompilerOptions& options) {
    using I = aarch64::Instruction;
    const auto price = [&](const machine::Instruction& op) -> std::optional<unsigned> {
        const auto cost = [&](InstructionCostId instruction) { return 2 * subtarget.instruction_cost(instruction).issue; };
        switch (decode_opcode(op.opcode)) {
        case Opcode::DebugAnchor: return 0;
        case Opcode::Cmp: case Opcode::CmpImmediate: return cost(I::Cmp);
        case Opcode::BCond: return cost(I::BEq);
        case Opcode::Cbz: case Opcode::Cbnz: return cost(I::Cbz);
        case Opcode::Tbz: case Opcode::Tbnz: return cost(I::Tbz);
        case Opcode::Mov: return cost(I::Mov);
        case Opcode::Movz: case Opcode::Movn: case Opcode::Movk: return cost(I::Movz);
        case Opcode::And: case Opcode::AndImmediate: return cost(I::And);
        case Opcode::Add: case Opcode::AddImmediate: case Opcode::AddShifted:
        case Opcode::AddExtended: case Opcode::AddLow: return cost(I::Add);
        case Opcode::Sub: case Opcode::SubImmediate: return cost(I::Sub);
        case Opcode::Adrp: return cost(I::Adrp);
        case Opcode::Adr: return cost(I::Adr);
        case Opcode::Ubfx: return cost(I::Ubfx);
        case Opcode::Sxtw: return cost(I::Sxtw);
        case Opcode::Uxtw: return cost(I::Mov);
        case Opcode::LoadU8: return cost(I::Ldrb);
        case Opcode::LoadU16: return cost(I::Ldrh);
        case Opcode::Load32: case Opcode::Load64:
            // Scalar, floating and vector loads share a mnemonic price.
            return cost(find_instruction_cost(subtarget.target(), "ldr").value_or(I::Ldr));
        case Opcode::LoadS32: return cost(I::Ldrsw);
        case Opcode::LoadPair32: case Opcode::LoadPair64: return cost(I::Ldp);
        case Opcode::Store8: case Opcode::Store16: case Opcode::Store32: case Opcode::Store64:
            return cost(find_instruction_cost(subtarget.target(), "str").value_or(I::Str));
        case Opcode::StorePair32: case Opcode::StorePair64: return cost(I::Stp);
        default: return std::nullopt;
        }
    };
    const native::DispatchPolicy policy{Opcode::B, Opcode::Br, 0, price, invert_branch};
    native::duplicate_dispatch_paths(function, subtarget, options, policy);
}

class Backend final : public native::FunctionBackend {
public:
    Backend() : FunctionBackend(target_facts()) {}

    native::JumpTableCosts dispatch_costs(const Subtarget& subtarget,
                                         const CompilerOptions& options, unsigned) const override {
        return jump_table_costs(subtarget, options);
    }

    std::string_view architecture() const override { return "aarch64"; }

    void format_directives(std::string& text, const Subtarget& cpu) const override {
        if (cpu.object_format() == ObjectFormat::MachO) text.insert(0, ".build_version macos, 11, 0\n");
    }

    void function_directives(std::string& text, const Subtarget& cpu) const override {
        std::string enter, leave;
        for (const auto& feature : subtarget_table_for(cpu.target())->features) {
            const auto name = feature.name;
            const bool enabled = cpu.has_feature(name);
            if (!feature.selectable || enabled == cpu.translation().has_feature(name)) continue;
            const auto directive = [&](bool on) {
                return std::string(on ? ".arch_extension " : ".arch_extension no") + std::string(name) + "\n";
            };
            enter += directive(enabled);
            leave += directive(!enabled);
        }
        text.insert(0, enter);
        text += leave;
    }

    native::MachineNames machine_names() const override {
        return aarch64::machine_names();
    }

    bool validate_hir(const hir::Module& hir_module, const Subtarget& subtarget,
                      const CompilerOptions& options, Diagnostics& diagnostics) const override {
        if (subtarget.object_format() == ObjectFormat::MachO) {
            if (options.code_model != CodeModel::Small)
                diagnostics.command_error("AArch64 Mach-O requires -mcmodel=small");
        } else if (subtarget.object_format() != ObjectFormat::Elf) {
            diagnostics.command_error("AArch64 code generation supports ELF and Mach-O objects only");
        }
        if (options.code_model == CodeModel::Large && options.position_independent) {
            diagnostics.command_error("AArch64 -mcmodel=large is incompatible with -fpic/-fpie");
        }
        for (const auto& object : hir_module.objects) {
            if (object.is_thread_local && !object.tls_model.empty() && subtarget.object_format() == ObjectFormat::MachO)
                diagnostics.error(object.location, "explicit ELF TLS models are unavailable on Mach-O");
            if (object.is_thread_local && object.tls_model == "local-dynamic" &&
                (!object.definition || object.alias_target) && object.visibility == hir::SymbolVisibility::Default)
                diagnostics.error(object.location, "local-dynamic TLS needs a definition in this module or non-default visibility");
        }
        validate_interfaces(hir_module, subtarget, diagnostics);
        return diagnostics.errors() == 0;
    }

protected:
    std::optional<SelectedFunction> select_function(const mir::ManagedFunction& function, const hir::Module& module,
                                                    const Subtarget& subtarget, const CompilerOptions& options,
                                                    Diagnostics& diagnostics) const override {
        return aarch64::select_function(function, module, subtarget, options, diagnostics);
    }

    native::RegisterFile register_file(const Subtarget& subtarget, const CompilerOptions& options,
                                       const AbiEntry& abi) const override {
        return allocation_register_file(subtarget, options, abi);
    }

    std::span<const native::MachinePassInfo> selected_passes() const override { return aarch64::selected_passes(); }

    std::optional<unsigned> lower_function(native::FunctionLowering& lowering) const override {
        auto& function = lowering.selected;
        const auto& hir_module = lowering.module;
        const auto& entity = lowering.entity;
        const auto& subtarget = lowering.subtarget;
        const auto& options = lowering.options;
        auto& local = lowering.diagnostics;
        auto& file = lowering.file;
        const auto& own = lowering.own;
        const auto result_width = optimize_selected(function.function, hir_module, subtarget, options,
            file, own, lowering.printer, local, lowering.callee_width);
        native::AllocationPolicy policy;
        policy.enabled = options.register_allocation || entity.naked;
        policy.track_fixed_operands = policy.read_bound_registers = entity.naked;
        policy.coalesce_colored_copies = options.register_allocation;
        policy.price_loop_phi_copies = options.register_allocation && options.cprop_registers &&
                                      options.optimize_for == OptimizationGoal::Speed && !entity.naked;
        policy.is_phi = [](const machine::Instruction& instruction) { return instruction.opcode == Opcode::Phi; };
        // Seed a packed loop's copy webs from its ABI registers. Without
        // reserving the web, a hot backedge can acquire its default color
        // before the parameter or return copy has a chance to choose it.
        std::unordered_map<std::uint32_t, std::vector<native::RankedEndpoint>> endpoints;
        std::unordered_set<std::uint32_t> local_selects;
        const auto packed = [](const machine::Instruction& instruction) {
            const auto opcode = decode_opcode(instruction.opcode);
            return (opcode >= Opcode::VectorAdd && opcode <= Opcode::VectorFaddp) ||
                   opcode == Opcode::VectorSelect || opcode == Opcode::VectorExtremum;
        };
        auto& body = function.function;
        body.frame.elide_noreturn_saves = machine::can_elide_saves(options, entity);
        if (options.optimize_for == OptimizationGoal::Speed && !entity.naked &&
            std::ranges::any_of(body.blocks, [&](const machine::Block& block) {
                return std::ranges::any_of(block.instructions, packed);
            })) {
            const auto depths = native::loop_depths(body);
            const auto packed_loops = std::ranges::count_if(body.blocks, [&](const machine::Block& block) {
                return depths[block.id.value] != 0 && std::ranges::any_of(block.instructions, packed);
            });
            if (packed_loops != 0) {
                const auto memory_blocks = std::ranges::count_if(body.blocks, [](const machine::Block& block) {
                    return std::ranges::any_of(block.instructions, [](const machine::Instruction& instruction) {
                        return instruction.may_load || instruction.may_store;
                    });
                });
                const bool direct_entry = packed_loops == 1 && memory_blocks == 1;
                using K = machine::RegisterKind;
                using Endpoint = native::RankedEndpoint;
                std::vector<std::pair<std::uint32_t, Endpoint>> seeds;
                std::vector<std::vector<std::uint32_t>> partners(body.virtual_registers.size());
                const auto link = [&](machine::Register a, machine::Register b) {
                    if (a.kind != K::Virtual || b.kind != K::Virtual || a.mode != b.mode) return;
                    partners[a.id].push_back(b.id);
                    partners[b.id].push_back(a.id);
                };
                for (const auto& block : body.blocks) {
                    const bool returns = !block.instructions.empty() &&
                        block.instructions.back().kind == machine::InstructionKind::Return;
                    for (const auto& instruction : block.instructions) {
                        if (instruction.opcode == Opcode::VectorSelect && depths[block.id.value] != 0 &&
                            instruction.defs.front().kind == K::Virtual)
                            local_selects.insert(instruction.defs.front().id);
                        if (instruction.opcode == Opcode::Phi) {
                            for (std::size_t i = 1; i < instruction.operands.size(); i += 2) {
                                link(instruction.defs.front(),
                                     std::get<machine::RegisterOperand>(instruction.operands[i]).value);
                            }
                            continue;
                        }
                        if (instruction.kind != machine::InstructionKind::Copy ||
                            instruction.defs.size() != 1 || instruction.uses.size() != 1) continue;
                        const auto to = instruction.defs.front();
                        const auto from = instruction.uses.front();
                        link(to, from);
                        if (direct_entry && block.id == body.entry && from.kind == K::Physical && to.kind == K::Virtual) {
                            seeds.emplace_back(to.id, Endpoint{static_cast<std::uint16_t>(from.id), 1});
                        }
                        if (returns && to.kind == K::Physical && from.kind == K::Virtual &&
                            vector_register(to.id) && from.mode.bits <= 64) {
                            seeds.emplace_back(from.id, Endpoint{static_cast<std::uint16_t>(to.id), 2});
                        }
                    }
                }
                // A PHI or copy can save an entire loop-edge transfer.
                // Prefer an in-place select only for a local result.
                std::erase_if(local_selects, [&](auto id) { return !partners[id].empty(); });
                for (const auto& [seed, endpoint] : seeds) {
                    std::vector<std::uint32_t> pending{seed};
                    while (!pending.empty()) {
                        const auto id = pending.back();
                        pending.pop_back();
                        auto& choices = endpoints[id];
                        if (std::ranges::any_of(choices, [&](const Endpoint& choice) {
                                return choice.unit == endpoint.unit && choice.priority == endpoint.priority;
                            })) continue;
                        choices.push_back(endpoint);
                        pending.insert(pending.end(), partners[id].begin(), partners[id].end());
                    }
                }
            }
        }
        // A parameter returned in its incoming register can satisfy both
        // copies with one color. Give that agreement priority over a
        // different argument competing for the result register. Where several
        // blocks return and nothing is called, a parameter that only arrives
        // there keeps it too: its copy would always run, but one before a
        // return not.
        if (options.optimize_for == OptimizationGoal::Speed && !entity.naked && body.entry.value < body.blocks.size()) {
            using K = machine::RegisterKind;
            std::unordered_map<unsigned, unsigned> incoming;
            for (const auto& i : body.blocks[body.entry.value].instructions) {
                if (i.kind != machine::InstructionKind::Copy || i.uses.size() != 1 || i.defs.size() != 1 ||
                    i.uses[0].kind != K::Physical || i.defs[0].kind != K::Virtual) break;
                incoming.emplace(i.defs[0].id, i.uses[0].id);
            }
            std::unordered_map<unsigned, unsigned> returned;
            bool calls = false;
            for (const auto& block : body.blocks) {
                calls |= std::ranges::any_of(block.instructions, [](const machine::Instruction& i) {
                    return i.kind == machine::InstructionKind::Call;
                });
                if (block.instructions.empty() || block.instructions.back().kind != machine::InstructionKind::Return)
                    continue;
                for (const auto& i : block.instructions) {
                    if (i.kind != machine::InstructionKind::Copy || i.uses.size() != 1 || i.defs.size() != 1 ||
                        i.uses[0].kind != K::Virtual || i.defs[0].kind != K::Physical) continue;
                    ++returned[i.defs[0].id];
                    const auto arg = incoming.find(i.uses[0].id);
                    if (arg != incoming.end() && arg->second == i.defs[0].id)
                        endpoints[arg->first].push_back({static_cast<std::uint16_t>(arg->second), 3});
                }
            }
            for (const auto& [parameter, unit] : incoming)
                if (const auto found = returned.find(unit); !calls && found != returned.end() && found->second > 1)
                    endpoints[parameter].push_back({static_cast<std::uint16_t>(unit), 3});
            // Straight-line leaves can reload the same spill just
            // before each use. Try extending the reload in a free
            // register, splitting again where pressure rises.
            if (!calls && body.blocks.size() == 1 && body.blocks.front().successors.empty() &&
                options.register_allocation && options.cprop_registers &&
                subtarget.in_order() && reload_latency(subtarget, 0) > 1) {
                policy.price_loop_spills = true;
                policy.split_reload_regions = true;
                policy.schedule_reloads = options.schedule_insns2;
            }
        }
        if (options.optimize_for == OptimizationGoal::Speed && options.register_allocation &&
            options.cprop_registers && options.schedule_insns && !entity.naked) {
            prefer_call_recurrences(body, endpoints);
        }
        // Keep structure results together near the start of the
        // volatile palette. Leave its first register to short-lived
        // temporaries, which get first pick in the allocator.
        if (options.register_allocation && (options.tree_slp_vectorize || options.tree_loop_vectorize)) {
            for (const auto& block : body.blocks) for (const auto& i : block.instructions) {
                if (i.opcode == Opcode::VectorLoadStructure || i.opcode == Opcode::VectorStoreStructure)
                    policy.track_fixed_operands = true;
                if (i.opcode != Opcode::VectorLoadColumns) continue;
                std::array<std::uint16_t, 4> run;
                unsigned length = 0;
                bool first = true;
                auto priority = static_cast<unsigned>(file.classes[1].order.size());
                for (auto color : file.classes[1].order) {
                    if (!file.available(color) || own.preserved_bits[color.first]) {
                        length = 0;
                        continue;
                    }
                    if (first) {
                        first = false;
                        continue;
                    }
                    run[length++] = color.first;
                    if (length != i.defs.size()) continue;
                    for (unsigned k = 0; k < length; ++k)
                        endpoints[i.defs[k].id].push_back({run[k], priority});
                    --priority;
                    length = 0;
                }
            }
        }
        if (policy.track_fixed_operands && !entity.naked) {
            // Keep the transport copies of a consecutive tuple at their
            // fixed endpoints. Give them priority over temporary results.
            using K = machine::RegisterKind;
            const auto prefer = [&](machine::Register v, machine::Register fixed) {
                if (v.kind == K::Virtual && fixed.kind == K::Physical && vector_register(fixed.id))
                    endpoints[v.id].push_back({static_cast<std::uint16_t>(fixed.id),
                                               static_cast<unsigned>(file.classes[1].order.size())});
            };
            for (const auto& block : body.blocks) for (const auto& i : block.instructions) {
                if (i.kind != machine::InstructionKind::Copy || i.defs.size() != 1 || i.uses.size() != 1) continue;
                prefer(i.defs[0], i.uses[0]);
                prefer(i.uses[0], i.defs[0]);
            }
        }
        if (!endpoints.empty())
            policy.ranked_endpoints = [&](std::uint32_t id) {
                const auto found = endpoints.find(id);
                return found != endpoints.end() ? found->second : std::vector<native::RankedEndpoint>{};
            };
        const bool size = options.optimize_for == OptimizationGoal::Size ||
                          options.optimize_for == OptimizationGoal::MinimumSize;
        policy.fewer_saves = size;
        bool frame_recipes = false;
        if (options.rematerialize) {
            const auto load = subtarget.instruction_cost(
                find_instruction_cost(subtarget.target(), "ldr").value_or(Instruction::Ldr));
            const auto form = subtarget.instruction_cost(body.frame.dynamic_stack ? Instruction::Sub : Instruction::Add);
            frame_recipes = options.register_allocation && !entity.naked && form.available && load.available &&
                (size || std::max(form.issue, form.latency) <= std::max(load.issue, load.latency));
            policy.is_rematerializable = [&](const machine::Instruction& instruction) {
                if (instruction.opcode == Opcode::StackAddress) {
                    const auto& at = std::get<machine::StackSlotOperand>(instruction.operands.front());
                    return frame_recipes && !at.offset && body.stack_slots[at.slot.value].kind == machine::StackSlotKind::Local;
                }
                return instruction.opcode == Opcode::MovImmediate || instruction.opcode == Opcode::Adrp ||
                       instruction.opcode == Opcode::AdrpGot || instruction.opcode == Opcode::Adr ||
                       instruction.opcode == Opcode::AddLow || instruction.opcode == Opcode::FmovImmediate;
            };
            if (options.register_allocation && !entity.naked) {
                const auto add = subtarget.instruction_cost(Instruction::Add);
                const bool faster = add.available && load.available &&
                    2 * std::max(add.issue, add.latency) < std::max(load.issue, reload_latency(subtarget, load.latency));
                policy.address_recipes = size ? native::AddressRecipes::Fewer
                    : faster ? native::AddressRecipes::Always : native::AddressRecipes::FewerExecuted;
            }
            if (options.register_allocation && !entity.naked && options.optimize_for == OptimizationGoal::Speed)
                policy.recipe_instructions = [](const machine::Instruction& recipe) {
                    if (recipe.opcode != Opcode::MovImmediate) return 1U;
                    return constant_instructions(std::get<machine::ImmediateOperand>(recipe.operands.front()).value,
                                                 recipe.defs.front().mode.bits > 32 ? 64U : 32U);
                };
            // Keep frequent reads eligible for a preserved register.
            // For size, move only a single formation without cloning it.
            if (frame_recipes) policy.rematerialize_across_calls = [size](
                const machine::Instruction& recipe, const native::CallSplitCosts& costs) {
                return recipe.opcode == Opcode::StackAddress &&
                       (size ? costs.uses == 1 : costs.use_weight <= costs.call_weight);
            };
        }
        if (options.register_allocation && !entity.naked)
            policy.exchange = size ? native::AllocationPolicy::Exchange::Size : native::AllocationPolicy::Exchange::Speed;
        policy.keep_region_reloads = options.optimize_for == OptimizationGoal::Speed;
        if (options.register_allocation && !entity.naked && options.optimize_for == OptimizationGoal::Speed)
            policy.lending_phi = Opcode::Phi;
        policy.loop_constants = options.move_loop_invariants;
        policy.prioritize_dispatch_base = options.register_allocation && !entity.naked &&
                                          options.optimize_for == OptimizationGoal::Speed;
        if (policy.prioritize_dispatch_base) {
            const auto load = subtarget.instruction_cost(
                find_instruction_cost(subtarget.target(), "ldr").value_or(Instruction::Ldr));
            if (load.available) policy.dispatch_load_cost = load.latency / std::max(1U, load.issue);
            const auto store = subtarget.instruction_cost(
                find_instruction_cost(subtarget.target(), "str").value_or(Instruction::Str));
            if (options.shrink_wrap && options.shrink_wrap_separate && load.available && store.available) {
                // A caller may read a reload immediately. Restores in
                // the epilogue only occupy issue slots. Discount the
                // second transfer, allowing for imperfect pairing.
                const unsigned save = store.issue + load.issue;
                const unsigned split = store.issue + std::max(load.issue, reload_latency(subtarget, load.latency));
                const bool link = options.omit_frame_pointer && !body.frame.dynamic_stack &&
                                  !body.frame.cfa_anchor_register;
                policy.call_save_prices = [&, save, split, link](const native::DenseSet& saved, std::uint16_t unit) {
                    const auto bits = own.preserved_bits[unit];
                    const bool vector = vector_register(unit);
                    unsigned count = link && !vector && bits == 64;
                    saved.each([&](std::size_t other) {
                        if (own.preserved_bits[other] == bits &&
                            vector_register(static_cast<std::uint32_t>(other)) == vector)
                            ++count;
                    });
                    return native::CallSavePrices{count % 2 ? save : 4 * save, 4 * split,
                                                  options.peephole2 ? split : 4 * split,
                                                  link ? 4 * save : 0U};
                };
            }
        }
        // Compare saves and restores at calls with reloads at reads.
        policy.call_split = [size](const native::CallSplitCosts& costs) {
            return size ? costs.uses + 1 >= 2 * costs.calls
                        : costs.use_weight + costs.hottest_use >= 2 * costs.call_weight;
        };
        policy.constraints = [&](const machine::Instruction& instruction) {
            return allocation_constraints(body, instruction);
        };
        const auto overwrites_first = [](const machine::Instruction& instruction) {
            switch (decode_opcode(instruction.opcode)) {
            case Opcode::VectorLd1Lane:
            case Opcode::VectorInsert:
            case Opcode::VectorInsertLane:
            case Opcode::VectorFmla:
            case Opcode::VectorFmls:
            case Opcode::VectorSadalp:
            case Opcode::VectorUadalp:
            case Opcode::VectorSqxtn2:
            case Opcode::VectorSqxtun2:
            case Opcode::VectorUqxtn2:
            case Opcode::VectorShrn2:
            case Opcode::VectorRshrn2:
            case Opcode::VectorSmlal2:
            case Opcode::VectorUmlal2:
            case Opcode::VectorSmlal:
            case Opcode::VectorUmlal:
            case Opcode::VectorSmlsl:
            case Opcode::VectorUmlsl:
            case Opcode::VectorMla:
            case Opcode::VectorMls:
            case Opcode::VectorFmlaElement:
            case Opcode::VectorFmlsElement: return true;
            default: return false;
            }
        };
        policy.destructive = [&](const machine::Instruction& instruction) -> std::vector<machine::OperandTie> {
            if (instruction.opcode == Opcode::VectorLoadThree) return {{1, 0}};
            if (instruction.opcode == Opcode::Bfi || instruction.opcode == Opcode::Bfxil) return {{0, 0}};
            // Interleaving extends the lifetimes of partial results.
            // Give coalescing a chance to repair a split accumulator.
            if (options.optimize_for == OptimizationGoal::Speed && options.schedule_insns &&
                subtarget.in_order() && overwrites_first(instruction))
                return {{0, 0}};
            // BSL, BIT and BIF overwrite the mask, false or true input.
            // Any one sharing the result avoids an extra vector copy.
            if (instruction.opcode == Opcode::VectorSelect &&
                local_selects.contains(instruction.defs.front().id)) return {{0, 0}, {0, 2}, {0, 1}};
            return {};
        };
        policy.preferred_uses = [&](const machine::Instruction& instruction) -> std::vector<std::size_t> {
            // A pair of scalars can stay where its first lane is.
            if (overwrites_first(instruction) || instruction.opcode == Opcode::VectorZip1) return {0};
            return {};
        };
        policy.save_cost = [](const native::DenseSet& saved, std::uint16_t unit) {
            return (unit > 0 && saved.contains(unit - 1U)) || saved.contains(unit + 1U) ? 0U : 1U;
        };
        // A direct store of a fixed input to its spill home can itself
        // need an address temporary. Choose it before assigning colors.
        native::DenseSet fixed(file.units.size());
        machine::for_each_instruction(body, [&](const auto& i) {
            for (const auto* regs : {&i.uses, &i.defs}) for (const auto reg : *regs)
                if (reg.kind == machine::RegisterKind::Physical) fixed.insert(reg.id);
        });
        unsigned scratch = frame_scratch;
        if (fixed.contains(scratch)) {
            for (unsigned reg = 17; reg >= 9; --reg) {
                if (fixed.contains(reg) || file.reserved.contains(reg)) continue;
                scratch = reg;
                body.expansion_registers.emplace().front().value = reg;
                break;
            }
        }
        // Check the actual spills and saves before excluding the scratch or
        // withdrawing frame recipes. Each decision can change once.
        std::optional<SelectedFunction> original;
        if (frame_recipes || !file.reserved.contains(scratch)) original = function;
        if (hir::fully_custom(hir_module, entity) &&
            std::ranges::none_of(entity.clobbers, [](std::string_view name) {
                return physical_register(name) == flags;
            })) {
            machine::for_each_instruction(function.function, [&](const auto& instruction) {
                const auto writes_flags = [](const auto& registers) {
                    return std::ranges::find(registers, flags_register()) != registers.end();
                };
                if (writes_flags(instruction.defs) || writes_flags(instruction.clobbers))
                    local.error(instruction.location, "AArch64 manual function must declare an NZCV clobber");
            });
            if (local.errors()) return std::nullopt;
        }
        const auto allocate = [&] {
            native::place_implicit_defs(function.function, policy.is_phi);
            if (!entity.naked) return native::allocate_registers(function.function, file, own, policy, local).valid;
            // Undeclared destinations can exhaust the register class before frame lowering.
            DiagnosticBuffer reports;
            Diagnostics trial(local, reports);
            const bool valid = native::allocate_registers(function.function, file, own, policy, trial).valid;
            if (valid || check_naked_writes(function, entity, local)) reports.replay(local);
            return valid;
        };
        for (;;) {
            if (!allocate()) return std::nullopt;
            lowering.printer.print(native::MachinePoint::Allocation, function.function);
            bool needs_scratch = false;
            if (!finalize_frame(function, entity, lowering.abi, own, options, local, needs_scratch)) return std::nullopt;
            if (needs_scratch && fixed.contains(scratch)) {
                local.error(body.location, "no free AArch64 frame address register for this interface");
                return std::nullopt;
            }
            // Price a local address as one instruction only while the
            // finished frame guarantees that for every local.
            const bool expensive = frame_recipes && (body.frame.local_size > 4095 ||
                (body.frame.dynamic_stack && body.frame.program->body_alignment > 16));
            const bool reserve = needs_scratch && !file.reserved.contains(scratch);
            if (!expensive && !reserve) break;
            if (expensive) frame_recipes = false;
            if (reserve) file.reserved.insert(scratch);
            if (frame_recipes || !file.reserved.contains(scratch)) function = *original;
            else function = std::move(*original);
        }
        if (options.combine_addresses && options.fold_frame_offsets)
            native::fold_frame_offsets(function.function, Opcode::StackAddress,
                Opcode::AddImmediate, Opcode::SubImmediate, policy.is_phi,
                [&](const machine::StackSlot& slot, std::int32_t, std::int32_t offset) {
                    const auto at = frame_address(function.function, slot);
                    return arithmetic_immediate(static_cast<std::uint64_t>(std::abs(at.offset + offset)));
                });
        return result_width;
    }

private:
    // FP-only A64 can load and store Q registers. A general Q-to-Q move
    // requires SIMD. Route surviving copies (including PHI copies) through
    // the same aligned slot as integer representation transfers.
    static void lower_quad_copies(machine::Function& function) {
        const auto slot = std::ranges::find(function.stack_slots, "$quad.transfer", &machine::StackSlot::name);
        if (slot == function.stack_slots.end()) return;
        const machine::StackSlotOperand memory{slot->id, 0, {128}};
        for (auto& block : function.blocks) {
            std::vector<machine::Instruction> code;
            for (auto& inst : block.instructions) {
                if (inst.kind == machine::InstructionKind::Copy && inst.defs.size() == 1 &&
                    inst.uses.size() == 1 && inst.operands.empty() && inst.defs[0].mode.bits == 128) {
                    auto save = inst;
                    save.kind = machine::InstructionKind::Target;
                    save.opcode = Opcode::Store128;
                    save.operands = {machine::RegisterOperand{inst.uses[0]}, memory};
                    save.defs.clear();
                    save.may_store = true;
                    code.push_back(std::move(save));
                    inst.kind = machine::InstructionKind::Target;
                    inst.opcode = Opcode::Load128;
                    inst.operands = {memory};
                    inst.uses.clear();
                    inst.may_load = true;
                }
                code.push_back(std::move(inst));
            }
            block.instructions.swap(code);
        }
    }

    // A lane insertion and a multiply-add copy their vector into
    // the result before they read the other operands, which must
    // therefore live elsewhere.
    static native::InstructionConstraints allocation_constraints(const machine::Function& body,
                                                                const machine::Instruction& instruction) {
        native::InstructionConstraints result;
        // GPR copies of byte, halfword and word values use the
        // same W register. Source and result may both stay live.
        const auto word = [&](machine::Register r) {
            return r.kind == machine::RegisterKind::Virtual && r.mode.bits <= 32 &&
                body.virtual_register_classes[r.id] == machine::VirtualRegisterClass::Integer;
        };
        if (instruction.kind == machine::InstructionKind::Copy && instruction.defs.size() == 1 &&
            instruction.uses.size() == 1 && !instruction.may_load && !instruction.may_store &&
            word(instruction.defs[0]) && word(instruction.uses[0])) result.same_bits = true;
        const auto opcode = decode_opcode(instruction.opcode);
        if (opcode == Opcode::Builtin && !instruction.ties.empty()) {
            const auto& tie = instruction.ties.front();
            for (std::size_t index = 0; index < instruction.uses.size(); ++index) {
                if (index != tie.use)
                    result.distinct.emplace_back(instruction.defs[tie.definition], instruction.uses[index]);
            }
        } else if (opcode == Opcode::StackAllocate) {
            // The result holds the high product and the probe distance
            // while both allocation temporaries are still live.
            for (const auto temp : instruction.clobbers)
                result.distinct.emplace_back(instruction.defs.front(), temp);
        } else if (opcode == Opcode::VectorLoadColumns || opcode == Opcode::VectorLoadRows) {
            for (unsigned j = 1; j < instruction.defs.size(); ++j)
                for (unsigned k = 0; k < j; ++k)
                    result.distinct.emplace_back(instruction.defs[j], instruction.defs[k]);
        } else if (opcode == Opcode::VectorInsertLane || opcode == Opcode::Bfi || opcode == Opcode::Bfxil ||
                   opcode == Opcode::VectorSadalp || opcode == Opcode::VectorUadalp ||
                   opcode == Opcode::VectorSqxtn2 || opcode == Opcode::VectorSqxtun2 ||
                   opcode == Opcode::VectorUqxtn2 || opcode == Opcode::VectorShrn2 || opcode == Opcode::VectorRshrn2) {
            result.distinct.emplace_back(instruction.defs.front(), instruction.uses[1]);
        } else if (opcode == Opcode::VectorFmla || opcode == Opcode::VectorFmls ||
                   opcode == Opcode::VectorMla || opcode == Opcode::VectorMls ||
                   opcode == Opcode::VectorSmlal || opcode == Opcode::VectorUmlal ||
                   opcode == Opcode::VectorSmlal2 || opcode == Opcode::VectorUmlal2 ||
                   opcode == Opcode::VectorSmlsl || opcode == Opcode::VectorUmlsl ||
                   opcode == Opcode::VectorFmlaElement || opcode == Opcode::VectorFmlsElement) {
            result.distinct.emplace_back(instruction.defs.front(), instruction.uses[1]);
            result.distinct.emplace_back(instruction.defs.front(), instruction.uses[2]);
        }
        return result;
    }

    // Blocks that end alike share one tail, and with it the instructions
    // that tear the frame down, where that saves more than a jump. A speed
    // goal shares only what rarely runs.
    static void share_tails(machine::Function& function, bool speed, bool size, unsigned dispatch_budget) {
        auto framed = machine::framed_blocks(function);
        // An early epilogue stays on the original block. Splitting off
        // its tail would run that suffix after the frame is gone.
        for (const auto id : function.frame.early_epilogues) framed[id.value] = false;
        const auto teardown = function.frame.program ? function.frame.program->epilogue.size() : 0U;
        native::CrossjumpPolicy policy;
        policy.is_phi = [](const machine::Instruction& value) { return value.opcode == Opcode::Phi; };
        policy.eligible = [](const machine::Instruction& value) {
            return value.kind != machine::InstructionKind::Scratch && value.opcode != Opcode::Builtin;
        };
        const bool final = size && function.frame.components.empty() && !function.frame.regional();
        policy.instruction_cost = [&](const machine::Instruction& value) {
            if (value.kind == machine::InstructionKind::Return)
                return final ? 1U : static_cast<unsigned>(1U + teardown);
            // A tail call takes the return's word; a jump may fall through.
            return value.kind == machine::InstructionKind::Branch || value.tail_transfer || value.must_tail ? 0U : 1U;
        };
        policy.condition_is_pure = [](const machine::Instruction&) { return true; };
        if (final) {
            (void)native::crossjump_final_tails(function, std::move(policy), std::move(framed),
                                                static_cast<unsigned>(teardown));
            return;
        }
        policy.shares = [&](machine::BlockId id) { return id.value >= framed.size() || framed[id.value]; };
        policy.dispatch_budget = dispatch_budget;
        if (speed) native::share_rare_tails(policy, function);
        (void)native::crossjump_allocated_tails(function, policy);
    }

    bool finalize_machine(machine::Module& module, const hir::Module& hir_module,
                          const Subtarget& base, const CompilerOptions& options,
                          Diagnostics& diagnostics) const override {
        if (!machine::verify(module, diagnostics)) return false;
        const auto is_phi = [](const machine::Instruction& instruction) { return instruction.opcode == Opcode::Phi; };
        for (auto& function : module.functions) {
            const auto& subtarget = hir_module.function(function.source).processor(base);
            auto file = allocation_register_file(subtarget, options, *abi_model(function.abi));
            file.home_address = access_scratch(function);
            const auto& entity = hir_module.function(function.source);
            if (entity.naked) {
                const auto layout = classify_function(hir_module, entity, subtarget, *abi_model(entity.abi));
                native::constrain_naked_registers(file, entity, result_registers(*layout), target_facts());
            }
            const auto own = native::preserved_by_function(file, subtarget, options, hir_module, entity, target_facts());
            native::AllocationVerification verification;
            verification.constraints = [&](const machine::Instruction& instruction) {
                return allocation_constraints(function, instruction);
            };
            if (!native::verify_allocation(function, file, own, is_phi, diagnostics, verification)) return false;
            native::erase_implicit_defs(function);
            // -g: where the variables are, from the liveness of the values
            // before their phis become copies, in the registers they take.
            if (!function.debug_states.empty()) {
                native::VariableLocations::Target target;
                target.is_phi = is_phi;
                target.reg = [&function](machine::Register value) -> std::optional<unsigned> {
                    if (value.kind == machine::RegisterKind::Physical) return dwarf_register(value.id);
                    if (value.id >= function.virtual_register_assignments.size() ||
                        !function.virtual_register_assignments[value.id])
                        return std::nullopt;
                    return dwarf_register(function.virtual_register_assignments[value.id]->value);
                };
                target.home = [](machine::Register) -> std::optional<native::DebugLocation> {
                    return std::nullopt;
                };
                native::VariableLocations(function, std::move(target)).resolve(function);
            }
            // Callers may already keep live values in the registers this
            // function's private clobber summary promised to preserve.
            if (options.ipa_ra && options.register_allocation && native::summarized(entity, options.position_independent)) {
                const auto written = native::written_registers(function, file, own, target_facts());
                for (const auto& unit : file.units) {
                    const auto id = unit.id.value;
                    if (own.preserved_bits[id] < unit.bits &&
                        !std::ranges::binary_search(written, id, {}, &machine::PhysicalRegisterId::value))
                        file.reserved.insert(id);
                }
            }
            // When there is no free temporary, three EORs exchange two registers.
            const bool simd = subtarget.has_feature("simd");
            if (!native::materialize_phi_copies(function, file, own, is_phi,
                    [&](machine::Register a, machine::Register b, const machine::Instruction& near) {
                        std::vector<machine::Instruction> code;
                        const bool packed = vector_register(a.id);
                        if (packed != vector_register(b.id) || (packed && !simd)) return code;
                        a.mode = b.mode = packed ? machine::i128 : machine::i64;
                        for (int step = 0; step < 3; ++step) {
                            machine::Instruction instruction;
                            instruction.opcode = packed ? Opcode::VectorEor : Opcode::Eor;
                            instruction.location = near.location;
                            instruction.defs = {step == 1 ? b : a};
                            instruction.uses = {a, b};
                            instruction.operands = {machine::RegisterOperand{a}, machine::RegisterOperand{b}};
                            // The arrangement of sixteen bytes.
                            if (packed) instruction.operands.push_back(machine::ImmediateOperand{1, 0, machine::i32});
                            code.push_back(std::move(instruction));
                        }
                        return code;
                    }, diagnostics)) return false;
            if (!simd) lower_quad_copies(function);
            (void)mark_frame_accesses(function, *abi_model(function.abi), options, diagnostics);
            optimize_allocated(function, options, subtarget, entity.naked);
            native::settle_resolved_locations(function);
            native::physicalize_registers(function);
            shrink_wrap_frame(function, hir_module.function(function.source),
                              hir_module, own, options);
            if (options.cprop_registers && options.register_allocation)
                elide_redundant_copies(function, options.optimize_for == OptimizationGoal::Speed);
            const bool size = options.optimize_for == OptimizationGoal::Size ||
                              options.optimize_for == OptimizationGoal::MinimumSize;
            if (options.crossjumping && options.register_allocation && !entity.naked)
                share_tails(function, options.optimize_for == OptimizationGoal::Speed, size,
                            native::dispatch_budget(function, subtarget, options));
            if (options.reorder_blocks && !entity.naked) {
                const native::DispatchPaths dispatches(function, native::dispatch_budget(function, subtarget, options));
                if (size) (void)native::compact_fallthroughs(function);
                else native::gain_fallthroughs(function, &dispatches);
            }
            // -freorder-blocks-and-partition: B reaches the other part, so a
            // conditional branch goes there through one.
            if (options.reorder_blocks_and_partition &&
                subtarget.object_format() == ObjectFormat::Elf &&
                native::may_partition(function, hir_module.function(function.source))) {
                native::PartitionPolicy policy;
                policy.stays = [&](machine::BlockId block) {
                    return std::ranges::any_of(function.labels, [&](const auto& label) {
                        return label.block == block;
                    });
                };
                (void)native::partition_cold_blocks(function, policy);
            }
            select_final_words(function, options.debug_info.has_value(), diagnostics, options.code_model,
                               probe_interval(options), subtarget.object_format());
            if (diagnostics.errors()) return false;
            if (options.machine_combine) reuse_integer_flags(function);
            duplicate_dispatch(function, subtarget, options);
            if (options.schedule_insns2 && options.optimize_for == OptimizationGoal::Speed &&
                !entity.naked)
                schedule_words(function, subtarget, options);
            relax_branches(function);
        }
        return diagnostics.errors() == 0;
    }

    bool verify_machine(const machine::Module& module, const Subtarget&, const CompilerOptions&,
                        Diagnostics& diagnostics) const override {
        bool valid = true;
        for (const auto& function : module.functions) {
            const auto allocated = [&](const machine::Register& value) {
                return value.kind == machine::RegisterKind::Physical ||
                       (value.id < function.virtual_register_assignments.size() &&
                        function.virtual_register_assignments[value.id]);
            };
            if (!function.frame.program ||
                function.frame.program->stack_pointer != gpr(stack_pointer, 64)) {
                diagnostics.error(function.location,
                                  "AArch64 frame program must use sp in the address mode");
                valid = false;
            }
            machine::for_each_instruction(function, [&](const machine::Instruction& instruction) {
                const auto opcode = decode_opcode(instruction.opcode);
                if (instruction.kind == machine::InstructionKind::Copy ||
                    (instruction.kind == machine::InstructionKind::Target &&
                     (opcode == Opcode::None || opcode == Opcode::Phi || opcode == Opcode::AtomicRmw ||
                      opcode == Opcode::MovImmediate || opcode == Opcode::StackAddress ||
                      opcode == Opcode::ReadStackPointer || opcode == Opcode::StackSave ||
                      opcode == Opcode::StackRestore || opcode == Opcode::StackAllocate ||
                      opcode == Opcode::VectorConstant || opcode == Opcode::ScalarPoolConstant ||
                      opcode == Opcode::VectorSelect))) {
                    diagnostics.error(instruction.location,
                                      "AArch64 Machine IR contains an unselected opcode '" +
                                          std::string(opcode_name(instruction.opcode)) + "'");
                    valid = false;
                }
                const bool frame = opcode >= Opcode::FrameAdd && opcode <= Opcode::FrameProbeEnd;
                if (frame != instruction.frame_effect.has_value()) {
                    diagnostics.error(instruction.location,
                                      "AArch64 frame opcode and effects disagree");
                    valid = false;
                }
                for (const auto* registers :
                     {&instruction.defs, &instruction.uses, &instruction.clobbers}) {
                    if (!std::all_of(registers->begin(), registers->end(), allocated)) {
                        diagnostics.error(instruction.location,
                                          "AArch64 instruction keeps an unallocated register");
                        valid = false;
                        return;
                    }
                }
            });
        }
        return valid;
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

} // namespace cross::aarch64
