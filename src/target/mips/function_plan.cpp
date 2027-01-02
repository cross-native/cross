// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/function_plan.hpp"

#include "backend/native/function_jobs.hpp"
#include "backend/native/list_schedule.hpp"
#include "backend/native/issue_listing.hpp"
#include "backend/native/machine_transform.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/issue.hpp"
#include "target/mips/relaxation.hpp"

#include <numeric>
#include <ranges>

namespace cross::mips::detail {

FunctionPlanner::FunctionPlanner(const mir::ManagedModule& managed,
                const hir::Module& hir_module,
                const Subtarget& subtarget,
                const CompilerOptions& options,
                Diagnostics& diagnostics,
                FunctionPlan& plan,
                native::DebugInfo* debug)
    : managed_(managed), hir_(hir_module), subtarget_(subtarget), options_(options),
      diagnostics_(diagnostics), plan_(plan), format_(subtarget.object_format()),
      debug_(debug && debug->active() ? debug : nullptr),
      debug_frames_(debug_ && debug_->frames()),
      // Assemblers read the n32/n64 and EABI register names for a 64-bit
      // address model and for an EABI object tag: $t0-$t3 denote
      // registers 12-15 and 8-11 are $a4-$a7. Numeric GPR operands read
      // identically under every naming convention; FPR names are shared.
      numeric_gprs_(hir_module.address_bits > 32 ||
                    elf_abi_tag(subtarget.abi_info()) !=
                        ElfAbiTag::Default),
      wide_addresses_(hir_module.address_bits > 32),
      pic_(pic_model(subtarget, options)) {
    const auto& instructions = subtarget.target().instruction_costs;
    for (std::size_t index = 0; index < instructions.size(); ++index) {
        issued_opcodes_.emplace(instructions[index].name, InstructionCostId{static_cast<std::uint16_t>(index)});
        if (subtarget.lacks_instructions() && !subtarget.has_instruction(
                InstructionCostId{static_cast<std::uint16_t>(index)})) {
            unavailable_.insert(instructions[index].name);
        }
    }
}

bool FunctionPlanner::requires_branch_base(const machine::Function& original, const BoundScheduler& scheduler) {
    if (original.needs_branch_base || !branch_scratch_available(original)) return false;
    auto function = original;
    plan_.next_label = 0;
    bool needs_branch_base = false;
    plan_function_code(function, scheduler, &needs_branch_base);
    plan_.directives.str({});
    return needs_branch_base;
}

namespace {

struct ClockListing final : mir::AssemblyListing {
    explicit ClockListing(const Subtarget& target) : cpu(target) {}
    const Subtarget& cpu;
    std::vector<PlannedCode> code;
    std::vector<std::size_t> positions;

    void edit(unsigned start, unsigned length, unsigned added, unsigned jump, bool filled) override;
    void annotate(std::string& text) override;
};

// A branch reaches from PC+4 to any signed 16-bit word displacement.
constexpr std::uint64_t pic_reach = 1U << 17;

struct PicBody {
    machine::Function* function{};
    std::uint64_t start{}, end{}, span{pic_reach};
    bool local{}, incoming{}, entry{}, clobbers_gp{}, measured{};
    std::vector<PicBody*> callers;
};

struct ShortCall {
    PicBody* caller;
    PicBody* callee;
    machine::Instruction* call;
    std::shared_ptr<const std::vector<machine::Instruction>> original;
};

void check_gp_inputs(const machine::Module& module, const hir::Module& hir,
                     std::vector<PicBody>& bodies) {
    using namespace machine;
    using enum Opcode;
    // Only direct entries for which *every* call loads $t9 through
    // the same GOT can dispense with the ordinary $t9 entry sequence.
    for (const auto& f : module.functions) {
        for (const auto& block : f.blocks) for (const auto& call : block.instructions) {
            if (call.kind != InstructionKind::Call || !call.direct_callee) continue;
            auto& callee = bodies[call.direct_callee->value];
            if (!callee.local) continue;
            callee.incoming = true;
            if (!call.local_program || call.local_program->size() < 3 ||
                (*call.local_program)[0].opcode != LateLw || (*call.local_program)[0].uses.front().id != 28 ||
                (*call.local_program)[1].opcode != LateAddiu ||
                hir.function(f.source).unit_index != hir.function(*call.direct_callee).unit_index)
                callee.local = false;
        }
    }
}

// Propagate calls that can return another base up to the next
// explicit reload. A cycle without such a call preserves $gp.
bool gp_reload(const machine::Instruction& word) {
    return word.opcode == Opcode::LateLw && word.defs.front().id == 28;
}

void find_gp_clobbers(std::vector<PicBody>& bodies) {
    using namespace machine;
    std::vector<PicBody*> pending;
    const auto clobber = [&](PicBody& b) {
        if (!std::exchange(b.clobbers_gp, true)) pending.push_back(&b);
    };
    for (auto& body : bodies) {
        if (!body.local || !body.incoming) continue;
        for (const auto& block : body.function->blocks) for (const auto& call : block.instructions) {
            if (call.kind != InstructionKind::Call ||
                (call.local_program && std::ranges::any_of(*call.local_program, gp_reload))) continue;
            if (call.direct_callee && bodies[call.direct_callee->value].local)
                bodies[call.direct_callee->value].callers.push_back(&body);
            else
                clobber(body);
        }
    }
    while (!pending.empty()) {
        auto& callee = *pending.back();
        pending.pop_back();
        for (auto* caller : callee.callers) clobber(*caller);
    }
}

// Include both complete functions and every possible alignment hole.
// An unknown extent starts a new window.
std::uint64_t pic_extent(const FunctionPlan& plan) {
    std::uint64_t span = std::max(plan.entry_alignment, 4U) - 4;
    for (const auto& item : plan.hazards.code()) {
        if (const auto* word = std::get_if<IssuedInstruction>(&item)) span += word->width * 4;
        if (const auto* data = std::get_if<LayoutDirective>(&item))
            span += data->bytes + data->alignment - 1;
    }
    return span;
}

} // namespace

std::unordered_set<std::uint32_t> FunctionPlanner::probe_branch_bases(
    machine::Module& module, const BoundScheduler& scheduler) {
    std::unordered_set<std::uint32_t> bases;
    const auto size = options_.optimize_for == OptimizationGoal::Size ||
                      options_.optimize_for == OptimizationGoal::MinimumSize;
    if (size && !wide_addresses_ && !far_calls() && options_.private_abi && options_.ipa_ra &&
        !options_.function_sections && !options_.section_group && !subtarget_.lacks_instructions() &&
        !release6(subtarget_) && !subtarget_.has_feature(Feature::FixR5900) &&
        hazard_group(managed_, subtarget_).empty())
        return shorten_pic_calls(module, scheduler);
    for (const auto& function : module.functions)
        if (requires_branch_base(function, scheduler)) bases.insert(function.source.value);
    return bases;
}

// Within one input section, branch directly to a private callee
// with the caller's GOT base. Long calls pass that same base in
// $gp, since they use it for the page load.
std::unordered_set<std::uint32_t> FunctionPlanner::shorten_pic_calls(
    machine::Module& module, const BoundScheduler& scheduler) {
    using namespace machine;
    using enum Opcode;
    const auto aliases = mir::alias_targets(hir_);
    std::vector<PicBody> bodies(hir_.functions.size());
    std::vector<machine::Function*> order;
    for (auto& f : module.functions) {
        auto& body = bodies[f.source.value];
        const auto& e = hir_.function(f.source);
        order.push_back(&f);
        if (e.target_override || e.naked || hir::manual_interface(e) || returns_twice_or_interrupt(e) ||
            e.section || e.mergeable || e.fixed_address ||
            native::own_section(e, options_) || !f.frame.program || f.needs_branch_base ||
            !branch_scratch_available(f) || std::ranges::any_of(f.blocks, [](const auto& block) {
                return std::ranges::any_of(block.instructions, [](const auto& op) {
                    return op.patch || op.opcode == Machine;
                });
            })) continue;
        body.function = &f;
        body.local = mir::private_direct_entry(e, aliases);
    }
    check_gp_inputs(module, hir_, bodies);
    find_gp_clobbers(bodies);
    std::vector<ShortCall> changed;
    for (auto& body : bodies)
        if (body.local && body.incoming) body.function->frame.program->before_prologue.clear();
    for (auto& caller : bodies) {
        if (!caller.function) continue;
        bool needs_home = false;
        for (auto& block : caller.function->blocks) for (auto& call : block.instructions) {
            if (call.kind != InstructionKind::Call || !call.local_program) continue;
            auto* local = call.direct_callee ? &bodies[call.direct_callee->value] : nullptr;
            if (auto it = std::ranges::find_if(*call.local_program, gp_reload); it != call.local_program->end()) {
                if (local && local->local && !local->clobbers_gp && it->uses.front().id != 1) {
                    auto words = std::make_shared<std::vector<machine::Instruction>>(*call.local_program);
                    words->erase(words->begin() + (it - call.local_program->begin()));
                    call.local_program = std::move(words);
                } else needs_home = true;
            }
            if (block.cold || !local || !local->local) continue;
            auto& callee = *local;
            const auto& code = *call.local_program;
            const auto transfer = call.tail_transfer ? code.size() - 1 : 2;
            if (code[transfer].opcode != (call.tail_transfer ? LateJr : LateJalr)) continue;
            machine::SymbolOperand target;
            target.name = label_prefix(*callee.function) + ".got";
            if (!callee.entry) {
                callee.function->frame.program->before_prologue.push_back(control_word(LateLabel, {}, {}, target));
                callee.entry = true;
            }
            changed.push_back({&caller, &callee, &call, call.local_program});
            std::vector<machine::Instruction> words(code.begin() + 2, code.end());
            auto& branch = words[transfer - 2];
            branch = call.tail_transfer ? control_word(LateB, {}, {}, target)
                                        : control_word(LateBal, {control_register("ra")}, {}, target);
            branch.delay_slot = code[transfer].delay_slot;
            call.local_program = std::make_shared<const std::vector<machine::Instruction>>(std::move(words));
        }
        auto& save = caller.function->frame.program->after_prologue;
        if (!needs_home && save.size() == 1 && save.front().opcode == LateSw &&
            save.front().uses.front().id == 28) save.clear();
    }

    // Use the ordinary far-branch probe to measure the shortened code
    // after slot selection and hazard padding. Each retry restores at
    // least one long form and only reschedules callers that grew.
    std::ranges::sort(order, [&](auto* a, auto* b) { return hir::emitted_before(hir_, a->source, b->source); });
    std::unordered_set<std::uint32_t> bases;
    for (;;) {
        std::uint64_t pos = 0;
        for (auto* f : order) {
            auto& body = bodies[f->source.value];
            if (!body.measured) {
                if (requires_branch_base(*f, scheduler)) bases.insert(f->source.value);
                else if (body.function) body.span = pic_extent(plan_);
                body.measured = true;
            }
            body.start = pos;
            pos += body.span;
            body.end = pos;
        }
        if (!bases.empty() || diagnostics_.errors()) break;
        if (!std::erase_if(changed, [](const ShortCall& change) {
            auto& caller = *change.caller;
            const auto& callee = *change.callee;
            if (std::max(caller.end, callee.end) - std::min(caller.start, callee.start) < pic_reach)
                return false;
            caller.measured = false;
            change.call->local_program = change.original;
            return true;
        })) break;
    }
    return bases;
}

std::unordered_set<std::uint32_t> hazard_group(const mir::ManagedModule& module,
                                                const Subtarget& subtarget) {
    const auto& target = subtarget.target();
    std::unordered_set<std::uint32_t> readers;
    for (const auto& function : module.functions) {
        for (const auto& value : function.values) {
            if (value.kind != mir::ValueKind::MachineInstruction) continue;
            const auto& form = instruction_form(target, value.instruction_form);
            if (std::ranges::any_of(form.hazard_uses, [&](const HazardFact& use) {
                return std::ranges::any_of(target.hazard_events, [&](const HazardEventEntry& event) {
                    return event.writes && event.fact.resource == use.resource;
                });
            })) {
                readers.insert(function.source.value);
                break;
            }
        }
    }
    if (readers.empty()) return {};
    auto group = readers;
    for (const auto& function : module.functions) {
        for (const auto& value : function.values) {
            if (value.kind != mir::ValueKind::Call || !value.callee) continue;
            if (readers.contains(value.callee->value)) group.insert(function.source.value);
            if (readers.contains(function.source.value)) group.insert(value.callee->value);
        }
    }
    return group;
}

mir::ManagedAssembly FunctionPlanner::run(
    machine::Module& module, const std::function<BoundScheduler(Diagnostics&)>& make_scheduler) {
    mir::ManagedAssembly result;
    if (format_ != ObjectFormat::Elf && !module.functions.empty()) {
        diagnostics_.error(
            module.functions.front().location,
            "native MIPS assembly currently requires an ELF target");
        return result;
    }
    // EF_MIPS_NAN2008 tells linkers and loaders the NaN encoding, also of
    // an object without functions.
    if (fp64a(subtarget_)) result.header = ".module fp=64\n.module nooddspreg\n";
    if (subtarget_.has_feature(Feature::Nan2008)) result.header += ".nan 2008\n";
    // SVR4 abicalls code: EF_MIPS_PIC and EF_MIPS_CPIC, as GNU as and
    // LLVM MC set them for both directives.
    if (pic_ != PicModel::None) result.header += ".abicalls\n.option pic2\n";
    if (elf_abi_tag(subtarget_.abi_info()) == ElfAbiTag::N32)
        result.header += ".section .mdebug.abiN32\n.previous\n";
    if (elf_abi_tag(subtarget_.abi_info()) == ElfAbiTag::Eabi32) {
        // GNU MIPS linkers use this conventional empty marker in addition
        // to EF_MIPS_ABI_EABI32.
        result.header += ".section .mdebug.eabi32\n.previous\n"
                         ".section .gcc_compiled_long32\n.previous\n";
    }
    // Debug tables and named group sections are populated in first-use
    // order by the emitter. A unit's functions in shared sections draw on
    // its literal pool in module order.
    const bool independent = !debug_ && !options_.section_group &&
        options_.print_machine_after.empty() && !subtarget_.lacks_instructions();
    const auto jobs = independent ? options_.jobs : 1;
    std::vector<std::size_t> order(module.functions.size());
    std::iota(order.begin(), order.end(), 0);
    native::FunctionJobs work(order);
    std::unordered_map<std::uint32_t, std::size_t> previous;
    for (const auto index : order) {
        const auto& entity = hir_.function(module.functions[index].source);
        if (!shares_unit_literals(entity)) continue;
        unit_literals_.try_emplace(entity.unit_index);
        const auto [last, first] = previous.try_emplace(entity.unit_index, index);
        if (!first) work.depend(index, std::exchange(last->second, index));
    }
    // Only direct neighbours of class readers can affect padding. Survey
    // their scheduled bundles with conservative incoming state before
    // parallel emission. An unresolved transfer contributes no credit.
    HazardBoundaries boundaries;
    const auto group = hazard_group(managed_, subtarget_);
    if (!group.empty()) {
        const auto aliases = mir::alias_targets(hir_);
        DiagnosticBuffer messages;
        Diagnostics local(diagnostics_, messages);
        auto quiet = options_;
        quiet.print_machine_after.clear();
        for (const auto& original : module.functions) {
            if (!group.contains(original.source.value)) continue;
            auto copy = original;
            const auto& cpu = hir_.function(copy.source).processor(subtarget_);
            FunctionPlan trial(cpu);
            FunctionPlanner probe(managed_, hir_, cpu, quiet, local, trial);
            trial.hazards.boundaries(nullptr, copy.source);
            if (!probe.plan_function_code(copy, make_scheduler(local)) ||
                local.errors() || !trial.hazards.survey(boundaries)) {
                boundaries = {};
                break;
            }
        }
        const auto unknown = [&](const auto& item) {
            const auto& entity = hir_.function({item.first});
            return entity.naked || !mir::private_direct_entry(entity, aliases);
        };
        std::erase_if(boundaries.entries, unknown);
        std::erase_if(boundaries.continuations, unknown);
    }
    std::vector<std::optional<mir::FunctionAssembly>> emitted(order.size());
    work.run(jobs, diagnostics_, [&](std::size_t index, Diagnostics& local) {
        auto& function = module.functions[index];
        const auto scheduler = make_scheduler(local);
        const auto& entity = hir_.function(function.source);
        if (&local == &diagnostics_ && !entity.target_override) {
            plan_.hazards.boundaries(&boundaries, function.source);
            emitted[index] = emit_function(function, scheduler);
        } else {
            const auto& cpu = entity.processor(subtarget_);
            FunctionPlan plan(cpu);
            FunctionPlanner planner(managed_, hir_, cpu, options_, local, plan, debug_);
            planner.parent_literals_ = &unit_literals_;
            plan.hazards.boundaries(&boundaries, function.source);
            emitted[index] = planner.emit_function(function, scheduler);
        }
    });
    plan_.hazards.boundaries(nullptr, {});
    for (auto& function : emitted)
        if (function) result.functions.push_back(std::move(*function));
    return result;
}

std::optional<mir::FunctionAssembly> FunctionPlanner::emit_function(
    machine::Function& function, const BoundScheduler& scheduler) {
    plan_.next_label = 0;
    const auto& entity = hir_.function(function.source);
    plan_.shared_literals = !shares_unit_literals(entity) ? nullptr
        : parent_literals_ ? &parent_literals_->at(entity.unit_index)
                           : &unit_literals_[entity.unit_index];
    plan_.used_shared_literals = false;
    plan_.stack_usage = {};
    if (!plan_function_code(function, scheduler)) return std::nullopt;
    if (managed_fully_custom(hir_, entity)) {
        auto allowed = manual_writes(subtarget_, hir_, entity);
        for (const auto& slot : function.stack_slots) {
            if (!slot.saved_register) continue;
            const auto reg = *slot.saved_register;
            allocated_register_units(subtarget_, function, reg, false, [&](auto unit) { allowed.set(unit); });
        }
        // Frame lowering maintains these registers and writes to zero vanish.
        allowed.set(0);
        if (!subtarget_.has_feature(Feature::Rsp))
            for (const auto id : {29U, 30U, 31U}) allowed.set(id);
        const auto special = [&](std::string_view name) {
            return std::ranges::find(entity.clobbers, name) != entity.clobbers.end();
        };
        // Calls can modify architectural state without a corresponding
        // register write in the caller's instruction stream.
        const auto paths = machine::return_paths(function);
        for (const auto& block : function.blocks) {
            if (!paths.contains(block.id)) continue;
            for (const auto& call : block.instructions) {
                if (call.kind != machine::InstructionKind::Call) continue;
                for (const std::string_view name : {"hi", "lo", "flags"}) {
                    if (special(name) || (name != "flags" && release6(subtarget_))) continue;
                    if (call_changes(hir_, call, name)) {
                        diagnostics_.error(call.location, "manual MIPS function calls an interface that clobbers '" +
                            std::string(name) + "' outside its clobber contract");
                        return std::nullopt;
                    }
                }
            }
        }
        for (const auto& item : plan_.hazards.code()) {
            const auto* word = std::get_if<IssuedInstruction>(&item);
            if (!word || !paths.contains(word->block)) continue;
            const auto& effects = word->effects;
            std::string_view missing;
            for (unsigned id = 0; id < 64; ++id)
                if (effects.writes.test(id) && !allowed.test(id))
                    missing = id < fpr_physical_base ? gpr_name({id}) :
                        subtarget_.has_feature(Feature::Rsp) ? rsp_names[id - fpr_physical_base] : fpr_name({id});
            if (effects.writes.test(hi_storage.value) && !special("hi")) missing = "hi";
            if (effects.writes.test(lo_storage.value) && !special("lo")) missing = "lo";
            if (effects.writes.test(hi1_storage) && !special("hi1")) missing = "hi1";
            if (effects.writes.test(lo1_storage) && !special("lo1")) missing = "lo1";
            if (effects.writes.test(sa_storage) && !special("sa")) missing = "sa";
            if ((effects.writes_fcc || effects.writes_fcsr) && !special("flags")) missing = "flags";
            if (!missing.empty()) {
                diagnostics_.error(entity.location, "manual MIPS function writes '" +
                    std::string(missing) + "' outside its clobber contract");
                return std::nullopt;
            }
        }
    }
    std::ostringstream out;
    native::EndingRecorder endings;
    if (release6(subtarget_))
        endings.begin(function, entity, options_, plan_.entry_alignment, 1U << 27, 4, "\tbc\t");
    else if (!may_end_short_loop(function))
        endings.begin(function, entity, options_, plan_.entry_alignment, 1U << 17, 8,
                      "\tbeq\t$0,$0,", "\tnop\n");
    std::shared_ptr<ClockListing> listing;
    std::span<std::size_t> positions;
    if (resolved_bool(options_, "f.asm-clocks") && pair_schedule(subtarget_)) {
        listing = std::make_shared<ClockListing>(subtarget_);
        listing->positions.resize(plan_.hazards.code().size());
        positions = listing->positions;
    }
    print_function_code(out, std::move(plan_.directives).str(), plan_.hazards.code(), numeric_gprs_,
                        function, endings, positions);
    if (listing) listing->code = plan_.hazards.take_code();
    plan_.directives.str({});
    emit_literal_pools(function, out);
    emit_jump_tables(function, out);
    auto recorded = endings.take();
    // A short call names an entry in this section. Keep that
    // entry in its own function, even when the whole body is a suffix.
    if (function.frame.program && !function.frame.program->before_prologue.empty() &&
        function.frame.program->before_prologue.back().opcode == Opcode::LateLabel)
        for (auto& exit : recorded.exits) exit.whole = false;
    // Short R5900 back edges need an empty slot. Keep a nop even
    // when a backward transfer into another function would fit.
    if (subtarget_.has_feature(Feature::FixR5900))
        for (auto& exit : recorded.exits)
            for (auto& word : exit.words) word.slot = false;
    return mir::FunctionAssembly{function.source, std::move(out).str(), plan_.stack_usage,
                                 plan_.used_shared_literals, std::move(recorded), std::move(listing)};
}

// The assembler temporary is outside allocation. A source or ABI can
// still bind it explicitly, and a naked function has no GOT frame.
bool FunctionPlanner::branch_scratch_available(const machine::Function& function) const {
    const auto& entity = hir_.function(function.source);
    const auto& abi = *abi_model(function.abi);
    const auto at = [](const auto& name) { return name && gpr_id(*name) == machine::PhysicalRegisterId{1}; };
    if (entity.naked || register_reserved(subtarget_.target(), options_, abi, "at") ||
        abi_carries_register(subtarget_.target(), abi, "at") || at(entity.result_location) ||
        std::ranges::any_of(entity.parameters, [&](const auto& p) { return at(p.physical_location); }))
        return false;
    const auto* body = managed_.find(function.source);
    return !body || std::ranges::none_of(body->slots, [&](const auto& slot) { return at(slot.physical_location); });
}

bool FunctionPlanner::prepare_function(machine::Function& function) {
    const auto& entity = hir_.function(function.source);
    plan_.frame_active = true;
    plan_.emitting_cold = false;
    plan_.dynamic_stack = has_dynamic_stack(function);
    plan_.active_signature = classify_entity(entity, function.location, {}, true);
    if (!plan_.active_signature) return false;
    plan_.anchor = {};
    plan_.pinned_frame = pinned_frame(function);
    plan_.emitted_instructions = 0;
    index_layout(function);
    index_spill_homes(function);
    plan_.hazard_forms.clear();
    plan_.opaque_forms = false;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (decode_opcode(instruction.opcode) != Opcode::Machine) continue;
            const auto& form = machine_form(instruction);
            if (!form.hazard_uses.empty() || !form.hazard_writes.empty()) {
                plan_.hazard_forms.push_back(&form);
            }
            // General or floating registers that a form reads or writes
            // without operands.
            for (const auto* names : {&form.implicit_reads, &form.implicit_writes}) {
                plan_.opaque_forms = plan_.opaque_forms ||
                    std::any_of(names->begin(), names->end(),
                                [](std::string_view name) {
                                    return physical_register_id(name).has_value();
                                });
            }
        }
    }
    plan_.issued_function = &function;
    plan_.hazards.begin(plan_.hazard_forms);
    plan_.naked_writable.reset();
    if (entity.naked) {
        // No frame: every value must already live in a register.
        if (!check_naked_storage(function)) return false;
        plan_.frame_size = 0;
        plan_.realignment = 0;
        plan_.saves_fp = false;
        plan_.saves_ra = false;
        plan_.naked_writable = naked_registers(function);
    } else if (function.frame.program) {
        const auto& frame = *function.frame.program;
        plan_.frame_size = frame.stack_size;
        plan_.realignment = frame.body_alignment > frame.entry_alignment ? frame.body_alignment : 0;
        if (plan_.realignment && function.frame.cfa_anchor_register)
            plan_.anchor = gpr_name(*function.frame.cfa_anchor_register);
    } else {
        return false;
    }
    analyze_gp(function);
    if (pic_ != PicModel::None) {
        if (layout_uses_register(plan_.active_signature->layout, "t9")) {
            diagnostics_.error(function.location,
                               "the function takes a value in $t9, which -mabicalls "
                               "callers set to its address");
            return false;
        }
        if (entity.naked && plan_.gp_setup) {
            diagnostics_.error(function.location,
                               "a naked function cannot reach symbols through the GOT "
                               "under -mabicalls");
            return false;
        }
        if (plan_.gp_after_prologue && !new_abi(subtarget_)) {
            diagnostics_.error(function.location,
                               "the ABI preserves $gp, which -mabicalls code with 32-bit "
                               "addresses sets up at entry");
            return false;
        }
    }
    plan_.framed = machine::framed_blocks(function);
    plan_.component_entry_saves.assign(function.blocks.size(), {});
    if (!function.frame.components.empty()) {
        std::vector<machine::FrameEffect> saves(function.frame.components.size());
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                if (!instruction.frame_effect ||
                    instruction.frame_effect->operation != machine::FrameOperation::Save) {
                    continue;
                }
                for (std::size_t index = 0; index < saves.size(); ++index) {
                    if (instruction.frame_effect->transfers.front().reg ==
                        function.frame.components[index].saved) {
                        saves[index] = *instruction.frame_effect;
                    }
                }
            }
        }
        const auto states = machine::component_entry_states(function);
        for (std::size_t block = 0; block < states.size() && block < function.blocks.size();
             ++block) {
            for (const auto index : states[block]) {
                plan_.component_entry_saves[block].push_back(saves[index]);
            }
        }
    }
    plan_.stack_usage = {plan_.frame_size + (plan_.anchor.empty() ? 0U : plan_.realignment - function.frame.stack_alignment),
                         has_dynamic_stack(function)};
    plan_.function_location = function.location;
    plan_.local_frame_base = function.frame.program ? function.frame.program->addresses->local.base.id : 29U;
    return true;
}

bool FunctionPlanner::may_end_short_loop(const machine::Function& function) const {
    if (!subtarget_.has_feature(Feature::FixR5900)) return false;
    std::unordered_map<std::uint32_t, std::size_t> position;
    for (const auto block : function.layout) {
        position.emplace(block.value, position.size());
    }
    // Slot planning can move a successor's only operation into a
    // conditional branch's slot and forward the branch to the successor's
    // jump target. Any back edge can therefore warrant measuring the loop.
    return std::ranges::any_of(
        function.blocks, [&](const machine::Block& block) {
            const auto at = position.find(block.id.value);
            return at != position.end() &&
                   std::ranges::any_of(
                       block.successors, [&](machine::BlockId successor) {
                           const auto target = position.find(successor.value);
                           return target != position.end() &&
                                  target->second <= at->second;
                       });
        });
}

std::optional<FunctionPlanner::LoopReadCost> FunctionPlanner::loop_load_pre_cost(
    machine::Function function, std::span<const unsigned char> original,
    std::span<const std::uint64_t> runs, unsigned header, bool from_predicate,
    const BoundScheduler& scheduler) {
    select_final_frames_and_calls(function);
    if (pic_ == PicModel::Pic && !function.needs_branch_base) {
        // A far PIC branch can add a GOT base and post-call reloads. Let
        // ordinary frame planning settle that requirement before pricing.
        FunctionPlan plan(subtarget_);
        FunctionPlanner probe(managed_, hir_, subtarget_, options_, diagnostics_, plan);
        if (probe.requires_branch_base(function, scheduler)) return {};
    }
    if (diagnostics_.errors() || !plan_function_code(function, scheduler)) return std::nullopt;

    // Final allocation can split critical edges for PHI copies and spills,
    // and can share the tail of multiple blocks. Charge each such edge its
    // incoming traffic from the original loop, regardless of its source line.
    std::vector<unsigned char> region(original.begin(), original.end());
    const auto common_runs = runs.first(original.size());
    std::vector<std::uint64_t> frequencies(common_runs.begin(), common_runs.end());
    region.resize(function.blocks.size());
    frequencies.resize(function.blocks.size());
    const auto edges = native::estimated_edge_probabilities(function);
    for (const auto& edge : function.blocks) {
        if (edge.id.value < original.size()) continue;
        const auto enters = [&](auto from) {
            return from.value < original.size() && original[from.value];
        };
        if (std::ranges::none_of(edge.predecessors, enters) || edge.successors.empty()) continue;
        if (edge.successors.size() != 1 || edge.successors.front().value >= original.size()) return {};
        const auto to = original[edge.successors.front().value];
        if (!to) continue;
        bool clean = to >= 2;
        for (const auto from : edge.predecessors) {
            if (!enters(from)) return {};
            clean &= original[from.value] >= 2;
            frequencies[edge.id.value] += apply_branch_probability(frequencies[from.value],
                native::edge_probability(edges, from.value, edge.id.value));
        }
        region[edge.id.value] = clean ? 2 : 1;
    }

    std::vector<const IssuedInstruction*> words;
    std::unordered_map<std::string_view, std::size_t> labels;
    for (const auto& item : plan_.hazards.code()) {
        if (const auto* word = std::get_if<IssuedInstruction>(&item))
            words.push_back(word);
        else if (const auto* label = std::get_if<PlannedLabel>(&item))
            labels.emplace(label->name, words.size());
    }
    const auto target = [&](const IssuedInstruction& transfer) {
        if (transfer.targets.size() == 1) {
            const auto found = labels.find(transfer.targets.front());
            if (found != labels.end() && found->second < words.size())
                return words[found->second];
        }
        return static_cast<const IssuedInstruction*>(nullptr);
    };
    LoopReadCost result;
    for (const auto* word : words) result.words += word->width;
    // Follow the issued control flow of one clean iteration. Both outcomes
    // pay for a likely slot, but only its taken edge executes the load.
    const auto start = labels.find(block_label(function, {header}));
    if (start == labels.end() || start->second >= words.size()) return {};
    auto entry = start->second;
    if (from_predicate) {
        // Different incoming slots may supply the header's leading arithmetic.
        // Its conditional transfer is common to every guarded iteration.
        std::optional<std::size_t> predicate;
        for (std::size_t i = 0; i < words.size(); ++i) {
            const auto& word = *words[i];
            if (word.block.value != header || (word.flow != WordFlow::Conditional &&
                                               word.flow != WordFlow::Annulled)) continue;
            if (predicate) return {};
            predicate = i;
        }
        if (!predicate) return {};
        entry = *predicate;
    }
    const auto accesses = [](const IssuedInstruction& w) {
        return w.effects.in(HazardEvent::Load) || w.effects.in(HazardEvent::Store);
    };
    const auto issue = [&](const IssuedInstruction& w) {
        return accesses(w) ? w.width : std::max(1U, subtarget_.instruction_cost(w.opcode).issue) * w.width;
    };
    const auto wait = [&](const IssuedInstruction* prev, const IssuedInstruction& next) {
        if (!prev || !accesses(*prev)) return 0U;
        const auto& cost = subtarget_.instruction_cost(prev->opcode);
        const auto held = accesses(next) ? std::max(1U, cost.issue) - 1 : 0U;
        if (!prev->effects.in(HazardEvent::Load) || (prev->effects.writes & next.effects.reads).none()) return held;
        return std::max(held, cost.latency - std::min(cost.latency, 1U));
    };
    unsigned work = 0;
    bool unresolved = false;
    std::vector<unsigned> path;
    std::vector<bool> active(words.size());
    const auto walk = [&](auto&& self, std::size_t pc, unsigned cycles,
                          const IssuedInstruction* prev) -> void {
        if (pc == entry && cycles) {
            cycles += wait(prev, *words[entry]);
            auto [it, added] = result.paths.try_emplace(path, cycles, cycles);
            if (!added) {
                it->second.first = std::min(it->second.first, cycles);
                it->second.second = std::max(it->second.second, cycles);
            }
            return;
        }
        if (pc >= words.size() || work >= 4096 || unresolved) return;
        const auto& w = *words[pc];
        if (w.block.value >= region.size() || region[w.block.value] < 2) return;
        if (active[pc]) {
            unresolved = true;
            return;
        }
        ++work;
        const bool record = region[w.block.value] == 3 && (path.empty() || path.back() != w.block.value);
        if (record) path.push_back(w.block.value);
        active[pc] = true;
        cycles += issue(w) + wait(prev, w);
        if (w.flow == WordFlow::Next) {
            self(self, pc + 1, cycles, &w);
        } else if (pc + 1 < words.size() && (w.flow == WordFlow::Jump ||
                   w.flow == WordFlow::Conditional || w.flow == WordFlow::Annulled)) {
            const auto& slot = *words[pc + 1];
            cycles += issue(slot);
            const auto to = w.targets.size() == 1 ? labels.find(w.targets.front()) : labels.end();
            if (to == labels.end()) unresolved = true;
            else self(self, to->second, cycles + wait(&w, slot), &slot);
            if (w.flow != WordFlow::Jump)
                self(self, pc + 2, cycles, w.flow == WordFlow::Annulled ? nullptr : &slot);
        } else {
            // A helper call or an unsupported transfer cannot certify the
            // remaining clean route, even if another arm reaches the header.
            unresolved = true;
        }
        active[pc] = false;
        if (record) path.pop_back();
    };
    walk(walk, entry, 0, nullptr);
    if (unresolved || work >= 4096 || result.paths.empty()) return {};
    double cycles = 0;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const auto& word = *words[i];
        if (word.block.value >= region.size() || !region[word.block.value]) continue;
        const auto* previous = i == 0 ? nullptr : words[i - 1];
        auto count = static_cast<double>(frequencies[word.block.value]);
        const bool likely_slot = previous && previous->flow == WordFlow::Annulled;
        const auto* taken = likely_slot ? target(*previous) : nullptr;
        cycles += count * issue(word);
        if (taken && previous->block.value < plan_.profile_edges.size()) {
            const auto odds = native::edge_probability(
                plan_.profile_edges, previous->block.value, taken->block.value);
            count *= static_cast<double>(odds) / branch_certain;
        }
        if (accesses(word)) {
            const auto* next = likely_slot ? taken
                : i + 1 < words.size() && words[i + 1]->block == word.block ? words[i + 1] : nullptr;
            if (next) cycles += count * wait(&word, *next);
        }
    }
    result.loop = cycles;
    return result;
}

// Fill an issued load delay with an independent integer word. At this
// point fallthroughs may adjoin blocks, and the transfer and its actual
// slot are visible. Labels, directives and slots still bound motion.
void fill_issued_load_delays(HazardPass& hazards, const Subtarget& subtarget) {
    using I = Instruction;
    auto words = hazards.code();
    const auto get = [&](std::size_t index) {
        return std::get_if<IssuedInstruction>(&words[index]);
    };
    const IssuedInstruction* word_before = nullptr;
    std::vector<bool> slots(words.size());
    for (std::size_t i = 0; i < words.size(); ++i) {
        const auto* word = get(i);
        if (!word) continue;
        if (word_before) {
            const auto flow = word_before->flow;
            slots[i] = flow == WordFlow::Conditional || flow == WordFlow::Annulled ||
                       flow == WordFlow::Jump || flow == WordFlow::Call;
        }
        word_before = word;
    }
    const auto independent = [](const WordEffects& donor, const WordEffects& crossed) {
        return (donor.reads & crossed.writes).none() &&
               (donor.writes & (crossed.reads | crossed.writes)).none();
    };
    const auto integer_work = [&](const IssuedInstruction& word) {
        const auto& effects = word.effects;
        if (word.width != 1 || word.flow != WordFlow::Next ||
            word.padding != HazardGap::None || word.encoding ||
            !effects.resources.empty() || effects.writes.test(1) ||
            effects.writes.test(28) || effects.writes.test(29) || effects.writes.test(31))
            return false;
        const auto cost = subtarget.instruction_cost(word.opcode);
        if (cost.issue != 1 || cost.latency != 1) return false;
        switch (static_cast<I>(word.opcode.value)) {
        case I::Addu: case I::Addiu: case I::Subu:
        case I::And: case I::Andi: case I::Or: case I::Ori:
        case I::Xor: case I::Xori: case I::Nor: case I::Move:
        case I::Sll: case I::Srl: case I::Sra:
        case I::Slt: case I::Sltu: case I::Slti: case I::Sltiu:
            return true;
        default: return false;
        }
    };

    bool changed = false;
    for (std::size_t i = 2; i + 1 < words.size(); ++i) {
        const auto* gap = get(i);
        const auto* load = get(i - 1);
        if (!gap || gap->padding != HazardGap::Load || !load || slots[i - 1] ||
            !load->effects.in(HazardEvent::Load) || !load->effects.delayed_result) continue;
        const auto offset = gap->directive_offset;
        if (load->directive_offset != offset) continue;

        const auto* previous = get(i - 2);
        if (previous && !slots[i - 2] && previous->directive_offset == offset &&
            integer_work(*previous) && independent(previous->effects, load->effects)) {
            // Start the load earlier and keep the earlier word on the
            // same execution path. Replay checks the new issue sequence.
            std::swap(words[i - 2], words[i - 1]);
            std::swap(words[i - 1], words[i]);
            changed = true;
            continue;
        }
        if (i + 2 == words.size()) continue;
        const auto* consumer = get(i + 1);
        const auto* later = get(i + 2);
        if (consumer && later && consumer->directive_offset == offset &&
            later->directive_offset == offset && consumer->flow == WordFlow::Next &&
            !slots[i + 2] && integer_work(*later) &&
            independent(later->effects, load->effects) &&
            independent(later->effects, consumer->effects)) {
            std::swap(words[i], words[i + 2]);
            changed = true;
            i += 2;
        }
    }
    if (!changed) return;
    const auto old_size = words.size();
    std::erase_if(words, [](const PlannedCode& record) {
        // Recompute every instance of the affected rule. Keep all other
        // gaps and the explicit NOPs selected for actual slots.
        const auto* word = std::get_if<IssuedInstruction>(&record);
        return word && word->padding == HazardGap::Load;
    });
    auto trial = hazards;
    trial.rebuild(std::move(words));
    if (trial.code().size() < old_size &&
        trial.verify([](const IssuedInstruction&) { return true; }).empty())
        hazards.rebuild(trial.take_code());
}

namespace {

struct IssuedOp {
    // What delays the word, and what orders it: those of its expansion too.
    IssuedRegisters itself, all;
    unsigned latency{}, issue{};
    bool memory{}, store{}, ordered{}, multiply{}, ordinary_load{};
    IssueClass kind{};
    bool bus_load{}, bus_store{};
    unsigned flag_reads{}, flag_writes{}, pair_selector{};
    unsigned width{1};
};

// The issue of words one at a time. The issue cost of a memory access holds
// the data cache, which only another access waits for, and that of any other
// word the pipeline.
class IssueClock {
public:
    unsigned start(const IssuedOp& op) const {
        auto at = op.memory ? std::max(cycle_, cache_) : cycle_;
        if (at < last_ready_)
            for (std::size_t unit = 0; unit < ready_.size(); ++unit)
                if (op.itself.reads.test(unit)) at = std::max(at, ready_[unit]);
        return at;
    }

    void issue(const IssuedOp& op) {
        const auto at = start(op);
        if (op.memory) cache_ = at + op.issue;
        cycle_ = at + (op.memory ? 1U : op.issue);
        if (at + op.latency <= cycle_ && last_ready_ <= cycle_) return;
        for (std::size_t unit = 0; unit < ready_.size(); ++unit)
            if (op.itself.writes.test(unit)) ready_[unit] = at + op.latency;
        last_ready_ = std::max(last_ready_, at + op.latency);
    }

    unsigned cycle() const { return cycle_; }

private:
    std::array<unsigned, IssuedUnits{}.size()> ready_{};
    unsigned cycle_{}, cache_{}, last_ready_{};
};

IssueClass issue_class(const IssuedInstruction& word, const IssuedOp& op) {
    using enum IssueClass;
    if (word.mnemonic == "eret") return Eret;
    if (word.flow != WordFlow::Next || word.mnemonic == "break") return Branch;
    if (word.opcode == Instruction::Sync) return Sync;
    if (!word.form) return Alu;
    const auto& form = *word.form;
    const auto units = op.itself.reads | op.itself.writes;
    const auto has_register = [&](OperandTypeId id) {
        return std::ranges::any_of(form.operands, [&](const ModelOperand& field) {
            return field.type.kind == OperandKind::Register && field.type.id == static_cast<unsigned>(id);
        });
    };
    if (std::ranges::find(form.features, "rsp") != form.features.end()) {
        if (std::ranges::any_of(form.operands, [](const auto& field) {
                return field.type.id == static_cast<unsigned>(OperandTypeId::Cp0);
            })) return Cop0;
        return op.memory ? Memory : has_register(OperandTypeId::Gpr) ? Move2 : Cop2;
    }
    if (std::ranges::find(form.features, "vu0") != form.features.end()) {
        return op.memory || has_register(OperandTypeId::Gpr) ? Move2 : Cop2;
    }
    if (units.test(sa_storage) && (units >> high_gpr).none()) return Sa;
    if (std::ranges::find(form.hazards, "pipe0") != form.hazards.end()) return Wide;
    if (units.test(hi1_storage) || units.test(lo1_storage)) return Mac1;
    if (units.test(hi_storage.value) || units.test(lo_storage.value)) return Mac0;
    if (std::ranges::find(form.hazards, "pipe1") != form.hazards.end() && !op.memory)
        return Lzc;
    if (word.opcode == Instruction::Clz || word.opcode == Instruction::Clo ||
        word.opcode == Instruction::Dclz || word.opcode == Instruction::Dclo) return Lzc;
    if (has_register(OperandTypeId::Cp0)) return Cop0;
    if (std::ranges::find(form.hazards, "from-coprocessor") != form.hazards.end() ||
        std::ranges::find(form.hazards, "to-coprocessor") != form.hazards.end()) return Move1;
    static const auto floating = [] {
        IssuedUnits mask;
        for (auto i = fpr_physical_base; i < fcc0.value; ++i) mask.set(i);
        return mask;
    }();
    if ((units & floating).any()) return op.memory ? Move1 : Cop1;
    return op.memory ? Memory : Alu;
}

class PairClock {
public:
    explicit PairClock(const Subtarget& cpu) : pipes_(cpu) {}

    IssueTime probe(const IssuedOp& op, native::IssueLine* line = nullptr) const {
        unsigned ready = 0;
        for (std::size_t i = 0; i < ready_.size(); ++i) {
            if (!op.itself.reads.test(i)) continue;
            ready = std::max(ready, ready_[i]);
            if (line) {
                auto& until = i < fpr_physical_base ? line->scalar : line->coprocessor;
                until = std::max(until, ready_[i]);
            }
        }
        const bool conflict = (previous_ & (op.itself.reads | op.itself.writes)).any() ||
            (flags_ & (op.flag_reads | op.flag_writes)) ||
            (op.pair_selector && previous_.test(op.pair_selector));
        return pipes_.start(op.kind, ready, conflict, op.bus_store);
    }

    unsigned start(const IssuedOp& op) const { return probe(op).at; }

    IssueTime issue(const IssuedOp& op, native::IssueLine* line = nullptr) {
        if (line) {
            line->before = cycle();
            line->blocked = pipes_.store_blocks();
            line->store = op.bus_store;
        }
        const auto time = probe(op, line);
        const auto shift = time.paired ? time.at + 1 - cycle() : 0;
        pipes_.issue(op.kind, time, op.issue - op.width + 1, op.bus_load, op.bus_store);
        // A two-word LI builds its result in place.
        if (op.width > 1) pipes_.issue(op.kind, {time.at + 1}, 1, false, false);
        for (std::size_t i = 0; i < ready_.size(); ++i) {
            if (shift && previous_.test(i)) ready_[i] += shift;
            if (op.itself.writes.test(i)) {
                const auto ready = time.at + op.latency;
                ready_[i] = pipes_.cost(IssueClass::Lockstep) ? std::max(ready_[i], ready) : ready;
            }
        }
        previous_ = op.itself.writes;
        flags_ = op.flag_writes;
        return time;
    }

    void taken(unsigned pc) { pipes_.taken(pc); }
    unsigned cycle() const { return pipes_.cycle(); }

private:
    PairIssue pipes_;
    IssuedUnits previous_;
    unsigned flags_{};
    std::array<unsigned, IssuedUnits{}.size()> ready_{};
};

template<bool Pairs>
IssuedOp issued_op(const Subtarget& subtarget, const IssuedInstruction& word, bool ordered_traps) {
    IssuedOp op;
    op.all = {word.effects.reads, word.effects.writes};
    op.store = word.effects.in(HazardEvent::Store);
    op.memory = op.store || word.effects.in(HazardEvent::Load);
    if (word.form) {
        op.itself = issued_registers(subtarget, word, *word.form);
        op.all.reads |= op.itself.reads;
        op.all.writes |= op.itself.writes;
        const auto memory = [](const ModelEffect& effect) {
            return effect.kind == ModelEffect::Kind::Resource && effect.name == "memory";
        };
        op.store |= std::ranges::any_of(word.form->writes, memory);
        op.memory |= op.store || std::ranges::any_of(word.form->reads, memory);
    }
    op.ordered = op.memory || (ordered_traps && word.mnemonic.find('.') != word.mnemonic.npos);
    const auto& cost = subtarget.instruction_cost(word.opcode);
    if constexpr (Pairs) {
        op.kind = issue_class(word, op);
        op.width = word.width;
        const bool move = (op.kind == IssueClass::Cop0 || op.kind == IssueClass::Move2) &&
            PairIssue(subtarget).cost(IssueClass::MoveAccess);
        op.bus_load = move || (op.kind == IssueClass::Memory && !op.store);
        op.bus_store = move || (op.kind == IssueClass::Memory && op.store);
        if (subtarget.has_feature(Feature::Rsp)) {
            // The allocator orders all implicit state. Only flag ports
            // interlock a pair, and control transfers select a single flag.
            const auto flags = [](IssuedUnits units) {
                return static_cast<unsigned>((units >> (rsp_storage + 3)).to_ulong()) & 7;
            };
            op.flag_reads = flags(op.all.reads);
            op.flag_writes = flags(op.all.writes);
            if (op.kind == IssueClass::Move2 && (op.flag_reads || op.flag_writes)) {
                const auto selected = 1U << (word.field(1).back() - '0');
                op.flag_reads &= selected;
                op.flag_writes &= selected;
            }
            if (op.kind == IssueClass::Cop2) {
                // The pair decoder sees the 01ddd field of a VMOV
                // or divider instruction as a vector register. The
                // element selector is not an input to the scoreboard.
                if (word.form->operands.size() > 1 && word.form->operands[1].name == "de")
                    op.pair_selector = fpr_physical_base + 8 + static_cast<unsigned>(word.field(1).back() - '0');
                // The compare/merge group tests both carry and compare
                // ports, including the one a particular form preserves.
                if (op.flag_reads & 2 || op.flag_writes & 2) op.flag_writes |= 3;
                if (word.mnemonic == "vabs") op.flag_writes |= 1;
                op.flag_reads |= op.flag_writes;
            }
            if (word.form && !word.form->operands.empty() &&
                word.form->operands.front().type.memory_bits == 128 &&
                word.form->operands.front().type.id == static_cast<unsigned>(OperandTypeId::RspVector)) {
                auto& units = op.store ? op.itself.reads : op.itself.writes;
                for (unsigned base = fpr_physical_base; base < fcc0.value; base += 8)
                    if (units.test(base))
                        for (unsigned i = 1; i < 8; ++i) units.set(base + i);
                op.all.reads |= op.itself.reads;
                op.all.writes |= op.itself.writes;
            }
        }
        op.ordinary_load = op.memory && !op.store && word.effects.ordinary_load;
    }
    op.multiply = word.effects.fp_multiply;
    op.latency = std::max(1U, cost.latency) + word.width - 1;
    op.issue = std::max(1U, cost.issue) + word.width - 1;
    return op;
}

// Word addresses survive reordering within a region. A backward edge
// describes the next iteration, including the branch and its actual slot.
struct IssueLayout {
    std::vector<unsigned> pc;
    std::unordered_map<std::string_view, std::size_t> labels;

    explicit IssueLayout(std::span<const PlannedCode> code) {
        unsigned offset = 0;
        for (const auto& record : code) {
            if (const auto* label = std::get_if<PlannedLabel>(&record))
                labels[label->name] = pc.size();
            pc.push_back(offset);
            if (const auto* word = std::get_if<IssuedInstruction>(&record)) offset += 4 * word->width;
            if (const auto* data = std::get_if<LayoutDirective>(&record)) {
                if (data->new_part) offset = 0;
                offset = ((offset + data->alignment - 1) & -data->alignment) + data->bytes;
            }
        }
    }

    std::optional<std::size_t> target(const IssuedInstruction& word) const {
        if (word.targets.size() != 1) return {};
        const auto it = labels.find(word.targets.front());
        if (it == labels.end()) return {};
        return it->second;
    }
};

bool has_slot(WordFlow flow) {
    return flow == WordFlow::Conditional || flow == WordFlow::Annulled ||
           flow == WordFlow::Jump || flow == WordFlow::Call;
}

// Mirror text edits on the issued words, including a moved delay
// slot. No assembly parsing and no annotations in instruction identity.
void ClockListing::edit(unsigned start, unsigned length, unsigned added, unsigned jump, bool filled) {
    const auto first = std::ranges::upper_bound(positions, start);
    const auto last = std::ranges::upper_bound(positions, start + length);
    const auto i = first - positions.begin();
    auto at = code.begin() + i;
    PlannedCode slot;
    if (filled && jump) slot = std::move(*at);
    at = code.erase(at, code.begin() + (last - positions.begin()));
    positions.erase(first, last);
    for (auto j = static_cast<std::size_t>(i); j < positions.size(); ++j)
        positions[j] = positions[j] - length + added;
    if (!added) return;
    if (!jump) {
        code.insert(at, PlannedLabel{{}, true});
        positions.insert(positions.begin() + i, start + added);
        return;
    }
    if (jump < added) {
        if (!filled) std::get<IssuedInstruction>(slot).opcode = Instruction::Nop;
        at = code.insert(at, std::move(slot));
        positions.insert(positions.begin() + i, start + added);
    }
    IssuedInstruction branch;
    branch.opcode = Instruction::Beq;
    branch.flow = jump < added ? WordFlow::Jump : WordFlow::Exit;
    code.insert(at, std::move(branch));
    positions.insert(positions.begin() + i, start + jump);
}

// Label-only fallthroughs are part of the same issue stream. Direct
// targets and transfers (including the slot) bound the listed blocks.
void ClockListing::annotate(std::string& text) {
    const IssueLayout layout(code);
    std::vector<std::string> notes(code.size());
    std::vector<bool> target(code.size());
    for (const auto& record : code) {
        if (const auto* word = std::get_if<IssuedInstruction>(&record))
            if (auto dest = layout.target(*word)) target[*dest] = true;
    }

    unsigned block = 0;
    std::vector<std::size_t> words;
    const auto flush = [&] {
        if (words.empty()) return;
        const auto word = [&](std::size_t i) -> const IssuedInstruction& {
            return std::get<IssuedInstruction>(code[words[i]]);
        };
        PairClock clock(cpu);
        if (words.size() >= 2) {
            const auto& last = word(words.size() - 2);
            const auto to = layout.target(last);
            if (has_slot(last.flow) && to && layout.pc[*to] == layout.pc[words[0]])
                for (auto index : words)
                    clock.issue(issued_op<true>(cpu, std::get<IssuedInstruction>(code[index]), false));
        }
        const auto base = clock.cycle();
        if (base) clock.taken(layout.pc[words[0]]);
        std::vector<native::IssueLine> lines;
        lines.reserve(words.size());
        for (std::size_t i = 0; i < words.size(); ++i) {
            auto op = issued_op<true>(cpu, word(i), false);
            // Either end of a two-word LI can have a different partner.
            const auto width = op.width;
            op.issue -= width - 1;
            op.latency -= width - 1;
            op.width = 1;
            for (unsigned part = 0; part < width; ++part) {
                auto& line = lines.emplace_back();
                line.record = words[i];
                const auto time = clock.issue(op, &line);
                line.start = time.at;
                line.hold = clock.cycle() - time.at - 1;
                line.second = time.paired;
                if (time.paired) lines[lines.size() - 2].start = time.at;
            }
        }
        const auto bank = cpu.has_feature(Feature::Rsp) ? "vector" : "coprocessor";
        for (std::size_t i = 0; i < lines.size(); ++i) {
            auto* next = i + 1 < lines.size() && lines[i + 1].second ? &lines[i + 1] : nullptr;
            notes[lines[i].record] += lines[i].comment(base, i == 0, bank, next);
        }
        notes[words.back()] += "\n\t# block " + std::to_string(++block) + " total " +
            std::to_string(clock.cycle() - base) + " clocks";
        words.clear();
    };
    bool slot = false;
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (const auto* label = std::get_if<PlannedLabel>(&code[i])) {
            if (!slot && (target[i] || label->external_entry)) flush();
        } else if (const auto* word = std::get_if<IssuedInstruction>(&code[i])) {
            words.push_back(i);
            if (slot || word->mnemonic == "break" ||
                (word->flow != WordFlow::Next && !has_slot(word->flow))) flush();
            slot = has_slot(word->flow);
        } else flush();
    }
    flush();
    std::string result;
    std::size_t copied = 0;
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (notes[i].empty()) continue;
        const auto end = positions[i] - 1;
        result.append(text, copied, end - copied);
        result += notes[i];
        copied = end;
    }
    result.append(text, copied);
    text = std::move(result);
}

// A pair at the head need not shorten the loop. It can displace
// another pair or merely wait longer for the same result. Replay the
// entire straight path from one taken edge to the next.
void align_paired_loops(HazardPass& hazards, const Subtarget& cpu, const EdgeCounts& edges,
                        unsigned entry_alignment, IssuedInstruction nop) {
    const auto alignment = 1U << PairIssue(cpu).cost(IssueClass::TargetAlign);
    if (alignment <= 4 || entry_alignment < alignment) return;
    const auto& code = hazards.code();
    const IssueLayout layout(code);
    // The odds of a branch, also past a block whose only word went into
    // the delay slot.
    const auto odds = [&](machine::BlockId from, machine::BlockId to) {
        std::uint64_t result = 0;
        for (const auto& [next, probability] : from.value < edges.size() ? edges[from.value] : EdgeCounts::value_type{})
            if (next == to.value || (edges[next].size() == 1 && edges[next].front().first == to.value))
                result += probability;
        return result;
    };
    std::vector<std::size_t> pads;
    unsigned added = 0;
    std::size_t start = 0;
    for (std::size_t i = 0; i + 1 < code.size(); ++i) {
        const auto* word = std::get_if<IssuedInstruction>(&code[i]);
        if (!word) {
            if (std::holds_alternative<LayoutDirective>(code[i])) break;
            continue;
        }
        if (word->flow == WordFlow::Next) continue;
        const auto target = layout.target(*word);
        const auto previous = start;
        start = i + 2;
        if (!target || *target < previous || *target >= i ||
            (word->flow != WordFlow::Conditional && word->flow != WordFlow::Jump) ||
            !std::holds_alternative<IssuedInstruction>(code[i + 1])) continue;
        const auto pc = layout.pc[*target] + added;
        if ((pc + 4) % alignment) continue;
        std::size_t head = *target;
        while (head > previous && std::holds_alternative<PlannedLabel>(code[head - 1])) --head;
        auto first = head;
        while (first < i && std::holds_alternative<PlannedLabel>(code[first])) ++first;
        if (first == i) continue;
        // One word on entry must buy more than one cycle on backedges.
        if (word->flow == WordFlow::Conditional &&
            odds(word->block, std::get<IssuedInstruction>(code[first]).block) <= branch_certain / 2) continue;
        std::vector<IssuedOp> body;
        for (auto j = first; j <= i + 1; ++j)
            if (const auto* op = std::get_if<IssuedInstruction>(&code[j]))
                body.push_back(issued_op<true>(cpu, *op, false));
        PairClock clock(cpu);
        clock.issue(body.front());
        if (!clock.probe(body[1]).paired) continue;
        for (std::size_t j = 1; j < body.size(); ++j) clock.issue(body[j]);
        const auto finish = [&](unsigned address) {
            auto next = clock;
            next.taken(address);
            for (const auto& op : body) next.issue(op);
            return next.cycle();
        };
        if (finish(pc + 4) < finish(pc)) {
            pads.push_back(head);
            added += 4;
        }
    }
    if (pads.empty()) return;
    auto padded = hazards.take_code();
    nop.effects.events.set(static_cast<unsigned>(HazardEvent::Instruction));
    for (auto at : std::views::reverse(pads)) {
        nop.directive_offset = std::get<PlannedLabel>(padded[at]).directive_offset;
        padded.insert(padded.begin() + static_cast<std::ptrdiff_t>(at), nop);
    }
    hazards.rebuild(std::move(padded));
}

} // namespace

// Order the words between labels, transfers, and words with other effects
// by the tuned CPU's costs where the last of them then issues sooner. By
// now frames and expansions are final, and so are slots but the empty ones,
// which take a word on two pipes where that saves a clock. Only ordinary reads
// can pass one another. With `ordered_traps` all accesses also keep their
// order relative to operations that may trap.
template<bool Pairs, class Clock>
static void schedule_words(HazardPass& hazards, const Subtarget& subtarget, bool ordered_traps, Clock initial) {
    const auto words = hazards.records();
    std::vector<bool> emptied(words.size());
    std::map<std::size_t, std::string> heads;
    const auto get = [&](std::size_t i) { return emptied[i] ? nullptr : std::get_if<IssuedInstruction>(&words[i]); };
    // A write that later words must stay clear of, or the reader of one.
    const auto guarded = [](const IssuedInstruction& word) {
        return !word.effects.resources.empty() || word.effects.in(HazardEvent::Cache);
    };
    const auto moves = [&](const IssuedInstruction& word) {
        const auto& effects = word.effects;
        const auto pinned = effects.writes.test(28) || effects.writes.test(29) || effects.writes.test(31);
        return word.form && !word.field_ends.empty() && word.flow == WordFlow::Next && !word.nop() &&
            word.padding == HazardGap::None && !word.encoding && word.jalr_hint.empty() && !guarded(word) &&
            !pinned && !effects.delayed_result && !effects.transfer_delay && !effects.reads_fcc &&
            !effects.writes_fcc && !effects.writes_fcsr && !effects.reads_hilo && !effects.writes_hilo &&
            !word.form->volatile_effect && !word.form->privileged &&
            word.form->control == InstructionControlEffect::None &&
            word.operands.find("%pcrel") == word.operands.npos && word.operands.find("$fcc") == word.operands.npos;
    };
    std::optional<IssueLayout> layout;
    if constexpr (Pairs) {
        const PairIssue pipes(subtarget);
        if (pipes.cost(IssueClass::TargetAlign) || pipes.cost(IssueClass::TakenDelay))
            layout.emplace(words);
    }
    std::vector<bool> movable(words.size()), slot(words.size());
    std::vector<PlannedCode> kept;
    // Without the interlock, a word that may follow a coprocessor transfer
    // stays there: its gap has been paid for.
    const bool interlocked = subtarget.has_feature(Feature::FpuTransferInterlocks) ||
        (Pairs && std::ranges::none_of(words, [](const auto& record) {
            const auto* word = std::get_if<IssuedInstruction>(&record);
            return word && word->effects.transfer_delay;
        }));
    bool follows = !interlocked;
    auto flow = WordFlow::Next;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const auto* word = get(i);
        if (!word) {
            follows = !interlocked;
            continue;
        }
        slot[i] = has_slot(flow);
        flow = word->flow;
        movable[i] = !slot[i] && !follows && moves(*word);
        follows = !interlocked && (slot[i] || word->effects.transfer_delay);
        if (kept.empty() && guarded(*word)) kept.assign(words.begin(), words.end());
    }

    bool changed = false;
    for (std::size_t begin = 0, end = 0; begin < words.size(); begin = end) {
        end = begin + 1;
        if (!movable[begin]) continue;
        while (end < words.size() && movable[end] && end - begin < native::ScheduleGraph::capacity &&
               get(end)->directive_offset == get(begin)->directive_offset) ++end;
        const auto count = static_cast<unsigned>(end - begin);
        // The slot of the transfer behind them may take one of them if it is
        // empty, or if it holds a copy of the word in front of its target,
        // `head`, where the branch would then go.
        bool fills = false;
        std::optional<std::size_t> head;
        if (Pairs && subtarget.has_feature(Feature::Rsp) && kept.empty() && end + 1 < words.size()) {
            const auto *transfer = get(end), *next = get(end + 1);
            fills = transfer && next && slot[end + 1] &&
                (transfer->flow == WordFlow::Conditional || transfer->flow == WordFlow::Jump);
            if (fills && !next->nop()) {
                const auto target = layout ? layout->target(*transfer) : std::nullopt;
                const auto* first = target && *target > 0 && *target < end ? get(*target - 1) : nullptr;
                fills = first && next->of_target && first->mnemonic == next->mnemonic && first->operands == next->operands;
                if (fills) head = *target - 1;
            }
        }
        if (count < 2 && !fills) continue;

        // The words that run right before and after these.
        auto entry = initial;
        auto first = begin;
        while (first > 0 && begin - first < (layout ? 8U : 3U)) {
            const auto* word = get(first - 1);
            if (!word || (word->flow != WordFlow::Next && word->flow != WordFlow::Conditional) ||
                (slot[first - 1] && get(first - 2) && get(first - 2)->flow != WordFlow::Conditional)) break;
            --first;
        }
        if (first != begin && guarded(*get(begin - 1))) continue;
        for (; first < begin; ++first) entry.issue(issued_op<Pairs>(subtarget, *get(first), ordered_traps));
        std::vector<IssuedOp> after;
        std::optional<std::size_t> taken;
        for (auto i = end; i < words.size() && (after.size() < 3 || (layout && slot[i])); ++i) {
            if (std::holds_alternative<LayoutDirective>(words[i])) break;
            const auto* word = get(i);
            if (!word) continue;
            after.push_back(issued_op<Pairs>(subtarget, *word, ordered_traps));
            if (word->flow == WordFlow::Next && !slot[i]) continue;
            if (layout && has_slot(word->flow)) {
                auto target = layout->target(*word);
                if (target && (*target < i || word->flow == WordFlow::Jump)) taken = target;
            }
            if (slot[i] || word->flow == WordFlow::Annulled || !has_slot(word->flow)) break;
        }
        if (end < words.size() && get(end) && guarded(*get(end))) continue;

        std::vector<IssuedOp> ops;
        ops.reserve(count);
        for (auto i = begin; i < end; ++i) ops.push_back(issued_op<Pairs>(subtarget, *get(i), ordered_traps));
        struct Plan {
            unsigned before{}, cycles{};
            std::vector<unsigned> order;
        };
        // The best order found of `ops` in front of `after`, with its clocks
        // and those of the order they are in.
        const auto solve = [&](const std::vector<IssuedOp>& ops, const std::vector<IssuedOp>& after, bool fewer,
                               std::optional<std::size_t> taken) {
            const auto count = static_cast<unsigned>(ops.size());
            const auto finish = [&](std::span<const unsigned> order) {
                auto clock = entry;
                for (const auto i : order) clock.issue(ops[i]);
                for (const auto& op : after) clock.issue(op);
                if constexpr (Pairs) {
                    if (taken) {
                        clock.taken(layout->pc[*taken]);
                        // Include enough of the successor for a late result
                        // in the slot and a missed first pair to matter.
                        unsigned issued = 0;
                        for (auto i = *taken; i < words.size() && issued < 8; ++i) {
                            if (std::holds_alternative<LayoutDirective>(words[i])) break;
                            if (!get(i) || (i < end && i >= begin + count)) continue;
                            if (i >= begin && i < end) clock.issue(ops[order[i - begin]]);
                            else clock.issue(issued_op<true>(subtarget, *get(i), ordered_traps));
                            ++issued;
                            if (slot[i]) break;
                        }
                    }
                }
                return clock.cycle();
            };
            Plan plan;
            plan.order.resize(count);
            std::iota(plan.order.begin(), plan.order.end(), 0U);
            plan.before = plan.cycles = finish(plan.order);
            auto busy = entry.cycle();
            for (const auto* list : {&ops, &after})
                for (const auto& op : *list) busy += op.memory ? 1U : op.issue;
            if constexpr (Pairs) {
                if (plan.before <= (count + after.size() + 1) / 2 || fewer) return plan;
            } else if (plan.before == busy) return plan;

            native::ScheduleGraph graph;
            for (auto j = count; j-- > 0;) {
                const auto& b = ops[j];
                if constexpr (Pairs) {
                    if (count < native::ScheduleGraph::capacity)
                        for (const auto& consumer : after)
                            if ((b.itself.writes & consumer.itself.reads).any())
                                graph.dependence(j, count, b.latency);
                }
                for (auto i = j; i-- > 0;) {
                    const auto& a = ops[i];
                    if ((a.itself.writes & b.itself.reads).any()) graph.dependence(i, j, a.latency);
                    const bool loads = Pairs && a.ordinary_load && b.ordinary_load;
                    if (a.memory && b.memory && !loads) graph.dependence(i, j, a.issue);
                    else if ((a.ordered && b.ordered && !loads) || (a.all.writes & (b.all.reads | b.all.writes)).any() ||
                             (a.all.reads & b.all.writes).any()) graph.precede(i, j);
                }
            }
            // Where -mfix4300 separates multiplies, the ends of the region do
            // not take one that meets an unknown or another multiply.
            const auto meets = [&](std::size_t i, bool within) {
                const auto* word = within ? get(i) : nullptr;
                return !word || word->effects.fp_multiply;
            };
            const bool opens = ops.front().multiply || !meets(begin - 1, begin > 0);
            const bool closes = ops.back().multiply || !meets(end, end < words.size());
            // Stores that wait for each other leave gaps that only other work
            // fills, so one order spends none of it before the last of them.
            for (const bool stores_first : {false, true}) {
                auto clock = entry;
                auto stores = std::ranges::count_if(ops, &IssuedOp::store);
                std::vector<unsigned> order;
                const bool complete = graph.schedule(count,
                    [&](unsigned i) {
                        if constexpr (Pairs)
                            return std::pair{clock.start(ops[i]), stores_first && !ops[i].memory};
                        return std::pair{clock.start(ops[i]), stores_first && stores > 1 && !ops[i].store};
                    },
                    [&](unsigned i) {
                        clock.issue(ops[i]);
                        stores -= ops[i].store;
                        order.push_back(i);
                    },
                    [&](unsigned i) {
                        return !ops[i].multiply || ((order.empty() ? opens : !ops[order.back()].multiply) &&
                                                    (order.size() + 1 < count || closes));
                    });
                if (const auto cycles = complete ? finish(order) : plan.cycles; cycles < plan.cycles) {
                    plan.cycles = cycles;
                    plan.order = std::move(order);
                }
            }
            return plan;
        };
        auto best = solve(ops, after, count < 2, taken);
        // A word that no later one needs can run in the empty slot.
        std::optional<unsigned> donor;
        if (fills) {
            const auto& transfer = after.front().all;
            auto reads = transfer.reads, writes = transfer.writes;
            bool memory = false, store = false;
            for (auto i = count; i-- > 0;) {
                const auto& op = ops[i];
                if (op.width == 1 && !(op.all.writes & (reads | writes)).any() && !(op.all.reads & writes).any() &&
                    !(op.memory && (store || (op.store && memory)))) {
                    auto rest = ops, behind = after;
                    rest.erase(rest.begin() + i);
                    behind[1] = op;
                    if (auto plan = solve(rest, behind, rest.size() < 2, head ? head : taken); plan.cycles < best.cycles) {
                        plan.before = best.before;
                        best = std::move(plan);
                        donor = i;
                    }
                }
                reads |= op.all.reads;
                writes |= op.all.writes;
                memory |= op.memory;
                store |= op.store;
            }
        }
        if (best.cycles == best.before) continue;
        std::vector<IssuedInstruction> ordered;
        ordered.reserve(count);
        for (const auto i : best.order) ordered.push_back(std::move(*get(begin + i + (donor && i >= *donor))));
        if (donor && head) {
            auto& transfer = *get(end);
            const auto* label = *head ? std::get_if<PlannedLabel>(&words[*head - 1]) : nullptr;
            const auto name = label ? label->name : transfer.targets.front() + ".head";
            if (!label) heads.emplace(*head, name);
            const auto fields = transfer.field_ends.size();
            transfer.operands.replace(fields > 1 ? transfer.field_ends[fields - 2] + 1 : 0, transfer.operands.npos, name);
            transfer.field_ends.back() = transfer.operands.size();
            transfer.targets.front() = name;
        }
        if (donor) {
            auto& filled = *get(end + 1);
            auto word = std::move(*get(begin + *donor));
            word.directive_offset = filled.directive_offset;
            filled = std::move(word);
            emptied[end - 1] = true;
        }
        std::ranges::move(ordered, words.begin() + static_cast<std::ptrdiff_t>(begin));
        changed = true;
    }
    if (changed && !kept.empty() &&
        !hazards.verify([](const IssuedInstruction&) { return true; }).empty())
        std::ranges::move(kept, words.begin());
    if (std::ranges::find(emptied, true) == emptied.end()) return;
    std::vector<PlannedCode> code;
    for (std::size_t i = 0; i < words.size(); ++i) {
        if (const auto head = heads.find(i); head != heads.end()) {
            const auto& first = std::get<IssuedInstruction>(words[i]);
            code.push_back(PlannedLabel{head->second, false, first.directive_offset, first.debug_mark});
        }
        if (!emptied[i]) code.push_back(std::move(words[i]));
    }
    hazards.rebuild(std::move(code));
}

void schedule_issued_words(HazardPass& hazards, const Subtarget& subtarget, bool ordered_traps) {
    if (pair_schedule(subtarget))
        schedule_words<true>(hazards, subtarget, ordered_traps, PairClock{subtarget});
    else
        schedule_words<false>(hazards, subtarget, ordered_traps, IssueClock{});
}

bool FunctionPlanner::lower_function_plan(machine::Function& function, const BoundScheduler& scheduler,
                                          bool measure, bool* needs_branch_base) {
    plan_.data.clear();
    if (!prepare_function(function)) return false;
    auto layout = plan_function(function);
    if (options_.schedule_insns2 && options_.register_allocation &&
        options_.optimize_for == OptimizationGoal::Speed &&
        !subtarget_.has_feature(Feature::FixR5900)) {
        schedule_bound_transfers(function, layout, scheduler);
    }
    plan_.next_label = layout.resume_labels;
    select_transfer_templates(function, layout);
    exchange_branch_slots(function, layout);
    fold_likely_slot_constants(function, layout);
    select_local_labels(function, layout);
    select_data_words(function, layout);
    audit_expansions(function, layout);
    fill_jump_slots(function, layout);
    if (debug_ && !function.debug_states.empty()) {
        // An ordinary slot runs on both edges of its branch. The edge that
        // did not provide its word has no original definition to invalidate
        // locations that still name the overwritten register.
        for (const auto id : layout.emitted_blocks) {
            const auto& plan = layout.block(id);
            if (!plan.taken_edge || (plan.primary && plan.primary->likely)) continue;
            const bool from_target = plan.branch_slot == BranchSlot::Successor;
            if (!from_target) {
                if (plan.branch_slot != BranchSlot::Ordinary || !plan.slot_source ||
                    plan.slot_source->block == id) continue;
                const auto& donor = layout.block(plan.slot_source->block).moved;
                const auto source = donor.find(plan.slot_source->index);
                if (source == donor.end() || source->second) continue;
            }
            const auto& slot = function.blocks[id.value].instructions.back().delay_slot;
            if (!slot) continue;
            for (const auto& def : slot->defs) {
                const auto reg = def.kind == machine::RegisterKind::Physical
                    ? std::optional{machine::PhysicalRegisterId{def.id}}
                    : machine::storage_register(function, def.id);
                if (!reg) continue;
                for (const auto to : function.blocks[id.value].successors)
                    if ((to == *plan.taken_edge) != from_target)
                        native::end_register_locations(function, to, 0, reg->value);
            }
        }
    }
    const bool fill_loads = options_.schedule_insns2 && options_.register_allocation &&
        options_.optimize_for == OptimizationGoal::Speed && !hir_.function(function.source).naked &&
        !subtarget_.has_feature(Feature::LoadInterlocks);
    const bool schedule_words = options_.schedule_insns2 && options_.register_allocation &&
        !hir_.function(function.source).naked && subtarget_.has_feature(Feature::LoadInterlocks) &&
        (subtarget_.issue_width() == 1 || pair_schedule(subtarget_));
    if ((fill_loads || schedule_words) && (debug_ || debug_frames_)) plan_.issued_debug.emplace(debug_);
    build_issued_stream(function, layout);
    if (release6(subtarget_) && options_.delayed_branch &&
        !hir_.function(function.source).naked)
        select_compact_transfers();
    plan_.hazards.pad_edges();
    if (fill_loads) fill_issued_load_delays(plan_.hazards, subtarget_);
    if (schedule_words)
        schedule_issued_words(plan_.hazards, subtarget_, trap_order(options_, hir_.function(function.source)));
    if (plan_.issued_debug) {
        plan_.issued_debug->finish(plan_.directives, plan_.hazards.records());
        plan_.issued_debug.reset();
    }
    if (schedule_words && pair_schedule(subtarget_) && options_.optimize_for == OptimizationGoal::Speed &&
        PairIssue(subtarget_).cost(IssueClass::TargetAlign))
        align_paired_loops(plan_.hazards, subtarget_, plan_.profile_edges, plan_.entry_alignment,
                           issued_word("nop", {}));
    if (needs_branch_base) {
        if (!branch_overflows(plan_.hazards.code(), plan_.entry_alignment).empty())
            *needs_branch_base = true;
    } else {
        relax_function_branches(function);
        if (release6(subtarget_) && options_.machine_combine &&
            !hir_.function(function.source).naked)
            select_pc_relative_addresses();
    }
    if (!measure && !needs_branch_base) {
        const auto error = plan_.hazards.verify([](const IssuedInstruction& word) {
            if (word.padding != HazardGap::None)
                return (word.nop() || word.opcode == InstructionCostId{Instruction::Ehb}) && word.operands.empty();
            return word.form && word.form->mnemonic == word.mnemonic && issued_fields_match(word, *word.form);
        });
        if (!error.empty()) diagnostics_.error(function.location, "invalid MIPS issued stream: " + error);
        print_final_layout(function, layout);
    }
    // Keep the donor stream available to the next short-loop plan.
    if (measure) {
        for (const auto& binding : layout.bindings) {
            function.blocks[binding.block.value].instructions[binding.index].delay_slot.reset();
        }
    }
    return true;
}

bool FunctionPlanner::plan_function_code(machine::Function& function, const BoundScheduler& scheduler,
                                         bool* needs_branch_base) {
    plan_.unfilled_slots.clear();
    if (may_end_short_loop(function)) {
        const auto cells = plan_.emitted_patch_cells;
        auto* const debug = std::exchange(debug_, nullptr);
        const auto errors = diagnostics_.errors();
        for (;;) {
            const bool lowered = lower_function_plan(function, scheduler, true, needs_branch_base);
            plan_.directives.str({});
            plan_.next_label = 0;
            plan_.stack_usage = {};
            plan_.emitted_patch_cells = cells;
            if (!lowered || diagnostics_.errors() != errors) break;

            const auto loops = filled_short_loops(plan_.hazards.code());
            const auto before = plan_.unfilled_slots.size();
            plan_.unfilled_slots.insert(loops.begin(), loops.end());
            if (plan_.unfilled_slots.size() == before) break;
        }
        debug_ = debug;
        if (diagnostics_.errors() != errors) return false;
    }
    if (!lower_function_plan(function, scheduler, false, needs_branch_base)) return false;
    if (subtarget_.has_feature(Feature::FixR5900) &&
        !filled_short_loops(plan_.hazards.code()).empty()) {
        diagnostics_.error(function.location,
                           "internal error: -mfix-r5900 left an "
                           "instruction in the delay slot of a "
                           "branch that ends a short loop");
    }
    return true;
}

} // namespace cross::mips::detail
