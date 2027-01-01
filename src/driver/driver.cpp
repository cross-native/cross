// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "driver/driver.hpp"

#include "assembler/assembler.hpp"

#if CROSS_ENABLE_LLVM_TEXT
#include "backend/llvm/llvm_ir.hpp"
#endif
#if CROSS_ENABLE_GCC_GIMPLE_TEXT
#include "backend/gcc/gimple_ir.hpp"
#endif
#include "backend/native/data_emitter.hpp"
#include "backend/native/function_cache.hpp"
#include "backend/native/interfaces.hpp"
#include "backend/native/call_interfaces.hpp"
#include "backend/native/machine_pipeline.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/stack_usage.hpp"
#include "backend/native/naked.hpp"
#include "backend/native/shared_endings.hpp"
#include "backend/native/unwind_records.hpp"
#include "common/allocation.hpp"
#include "common/code_address.hpp"
#include "common/options.hpp"
#include "common/relocation_addend.hpp"
#include "common/sample_profile.hpp"
#include "common/source.hpp"
#include "common/workers.hpp"
#include "frontend/lexer.hpp"
#include "frontend/builtin_registry.hpp"
#include "frontend/embed.hpp"
#include "frontend/parser.hpp"
#include "frontend/preprocessor.hpp"
#include "frontend/procedural.hpp"
#include "frontend/semantic.hpp"
#include "frontend/syntax.hpp"
#include "middle/hir.hpp"
#include "middle/initializer.hpp"
#include "middle/codegen_module.hpp"
#include "middle/data_ir.hpp"
#include "middle/mir.hpp"
#include "middle/mir_fit_cache.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_merge.hpp"
#include "model/model.hpp"
#include "target/backend.hpp"
#include "target/assembly_format.hpp"
#include "target/target.hpp"
#include "target/instruction_constraints.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

namespace cross {
namespace {

TypePtr patch_address_type(PatchAddressRepresentation representation, unsigned address_bits) {
    if (!patch_address_storage_bytes(representation, address_bits)) return {};
    switch (representation) {
    case PatchAddressRepresentation::Unavailable: return {};
    case PatchAddressRepresentation::FlatUptr: return builtin_type(BuiltinType::Uptr);
    }
    return {};
}

template <typename LayoutFor>
void install_evaluation_layout_queries(Program& current, const TargetInfo* target,
                                       const Subtarget& subtarget, LayoutFor layout_for) {
    current.evaluation_size_of = [layout_for, target](const TypePtr& type)
        -> ContinuationTask<std::optional<std::uint64_t>> {
        const auto layout = co_await layout_for(type);
        if (!layout) co_return std::nullopt;
        co_return hir::layout_size(*layout, layout->intern_type(type), *target);
    };
    current.evaluation_align_of = [layout_for, target](const TypePtr& type)
        -> ContinuationTask<std::optional<std::uint64_t>> {
        const auto layout = co_await layout_for(type, EvaluationLayoutKind::Alignment);
        if (!layout) co_return std::nullopt;
        co_return hir::layout_alignment(*layout, layout->intern_type(type), *target);
    };
    current.evaluation_atomic_is_lock_free = [layout_for, target, &subtarget](const TypePtr& type)
        -> ContinuationTask<std::optional<bool>> {
        const auto layout = co_await layout_for(type);
        if (!layout) co_return {};
        co_return hir::lock_free_atomic_type(*layout, layout->intern_type(type), *target, subtarget);
    };
    current.evaluation_relocation_addend = [](const RelocationAddend& value) {
        // Both source-entity and Data IR relocation records currently carry
        // signed 64-bit displacements, independently of the selected ABI width.
        return relocation_addend_i64(value).has_value();
    };
    current.evaluation_address_space_type_error = [target](std::uint32_t number) {
        return address_space_type_error(*target, number);
    };
    current.evaluation_patch_value_capabilities = [target, &subtarget, &current](const TypePtr& type)
        -> std::optional<EvaluationPatchValueCapabilities> {
        // Enums use their underlying scalar materializer. Top-level source
        // qualifiers do not create a different machine representation.
        const auto* entry = type && type->kind == Type::Kind::Builtin
            ? find_patch_value_materializer(*target, type_name(builtin_type(type->builtin))) : nullptr;
        if (!entry || !subtarget.supports_registry_feature(entry->feature)) return {};
        return EvaluationPatchValueCapabilities{patch_address_type(entry->patch_address, current.address_bits),
                                                entry->supports_symbol_relocation};
    };
    current.evaluation_patch_operand_capabilities = [target, &subtarget, &current](std::string_view instruction,
        std::size_t index, std::size_t count, const TypePtr& type) {
        std::vector<EvaluationPatchValueCapabilities> candidates;
        if (!type || type->kind != Type::Kind::Builtin || type->nominal_key() != NominalTypeKey{})
            return candidates;
        const auto name = type_name(builtin_type(type->builtin));
        const auto bits = type->builtin == BuiltinType::Iptr || type->builtin == BuiltinType::Uptr
            ? current.address_bits : type_bits(type);
        for (const auto* form : find_instruction_forms(*target, instruction)) {
            if (form->operands.size() != count || index >= count ||
                subtarget.form_conflict(*form)) continue;
            const auto& operand = form->operands[index];
            if (patch_operand_accepts_type(operand, name, bits)) candidates.push_back({
                patch_address_type(operand.patch_address, current.address_bits), operand.patch_supports_symbol_relocation,
                EvaluationInstructionFormId{static_cast<std::size_t>(form - target->instructions.data())}});
        }
        return candidates;
    };
    current.evaluation_instruction_source = [target, &subtarget](std::string_view name,
        std::span<const EvaluationInstructionOperand> operands) {
        return instruction_source_error(*target, subtarget, name, operands);
    };
    current.instruction_subtarget = &subtarget;
    current.managed_read_only_register = [target](std::string_view name) {
        const auto* view = find_register(*target, name);
        return view && view->managed_read_only();
    };
    current.register_storage = [target](std::string_view name) {
        const auto* view = find_register(*target, name);
        return view ? view->storage : name;
    };
    current.instruction_flow = [target, &subtarget](std::string_view name, std::size_t count) {
        using Control = InstructionControlEffect;
        Program::InstructionFlow flow{};
        bool found = false, falls = false;
        for (const auto* form : find_instruction_forms(*target, name)) {
            if (form->operands.size() != count || subtarget.form_conflict(*form)) continue;
            found = true;
            falls |= form->control == Control::None || form->control == Control::ConditionalBranch;
            if (form->control == Control::RawReturn) flow.exits = true;
            if (form->control != Control::ConditionalBranch && form->control != Control::UnconditionalBranch)
                continue;
            const auto label = std::ranges::find(form->operands, true, &InstructionOperandEntry::allow_label);
            if (label == form->operands.end()) flow.exits = true;
            else flow.label = static_cast<std::size_t>(label - form->operands.begin());
        }
        flow.stops = found && !falls;
        return flow;
    };
    current.evaluation_member_layout = [layout_for](
        const TypePtr& owner, const MemberName& name)
        -> ContinuationTask<std::optional<EvaluationMemberLayout>> {
        const auto layout = co_await layout_for(owner);
        if (!layout) co_return {};
        const auto id = layout->intern_type(owner);
        const auto& type = layout->type(id);
        if (!type.record) co_return std::nullopt;
        const auto* member = layout->member(*type.record, name);
        if (!member) co_return std::nullopt;
        co_return EvaluationMemberLayout{
            member->offset, member->alignment,
            member->bit_width, member->bit_offset, member->unit_bytes};
    };
    current.evaluation_initializer_plan = [layout_for, target, &current](
        const Expr& expression, const TypePtr& destination) -> ContinuationTask<EvaluationInitializerPlan> {
        const bool dynamic_array = destination && destination->kind == Type::Kind::Array &&
            destination->lanes == 0;
        const auto layout = co_await layout_for(dynamic_array ? destination->element : destination);
        if (!layout) co_return EvaluationInitializerPlan{.items = {}, .valid = false,
            .error_location = expression.location,
            .error_message = "target layout is unavailable for this initializer"};
        co_return initializer::build_for_evaluation(expression, destination, current, *layout, *target);
    };
    current.evaluation_initializer_types = [layout_for, target, &current](
        const Expr& expression, const TypePtr& destination, std::span<const Expr* const> deferred)
        -> ContinuationTask<EvaluationInitializerTypePlan> {
        // Type selection must not demand physical record layout. Keep the
        // resolved type/ABI registry, but acquire no destination byte offsets.
        const auto layout = co_await layout_for(builtin_type(BuiltinType::U8));
        if (!layout) co_return EvaluationInitializerTypePlan{.items = {}, .valid = false,
            .error_location = expression.location,
            .error_message = "target layout is unavailable for this initializer"};
        co_return initializer::types_for_evaluation(expression, destination, current, *layout, *target, deferred);
    };
}

// The last demand-driven view, valid while the record table is unchanged. A
// query it does not cover extends it in the same evaluation layout scope.
struct CompletedEvaluationLayoutView {
    std::shared_ptr<hir::Module> layout;
    // Proofs retain private views, so they last only as long as the view.
    RecordSourceProofs proofs;
    const RecordDecl* records{};
    std::size_t count{};

    std::shared_ptr<hir::Module> find(const Program& program, const TypePtr& type) {
        if (records != program.records.data() || count != program.records.size()) layout.reset();
        return layout && hir::extended_layout_view_covers(*layout, program, type) ? layout : nullptr;
    }

    // After a missed find: the view to extend if it has the current scope and
    // no caller still reads it; otherwise the query starts a new view.
    std::optional<hir::Module> seed(const Program& program) {
        if (!layout || layout.use_count() != 1 || !layout->evaluation_layout_scope ||
            layout->evaluation_layout_scope != program.evaluation_layout_scope) {
            proofs = {};
            return std::nullopt;
        }
        auto view = std::move(*layout);
        layout.reset();
        return view;
    }

    // An extension replaces the view it extends; a new view replaces the kept
    // one only if it covers its query.
    void retain(const Program& program, const TypePtr& type, std::shared_ptr<hir::Module> view, bool extended) {
        if (!extended && !hir::layout_view_covers(*view, program, type)) return;
        layout = std::move(view);
        records = program.records.data();
        count = program.records.size();
    }
};

void install_early_evaluation_layout(Program& program, const CompilerOptions& options,
                                     const TargetInfo* target, const Subtarget& subtarget) {
    // Source publication and exact private graph ownership bound view reuse.
    // Preparation and cycle/resource checks still precede each query.
    using Query = std::pair<TypePtr, EvaluationLayoutKind>;
    auto active_layout_queries = std::make_shared<std::vector<Query>>();
    auto completed = std::make_shared<CompletedEvaluationLayoutView>();
    install_evaluation_layout_queries(program, target, subtarget, [&, target, active_layout_queries, completed](
        TypePtr type, EvaluationLayoutKind kind = EvaluationLayoutKind::Complete) -> ContinuationTask<std::shared_ptr<hir::Module>> {
        if (active_layout_queries->size() >= program.evaluation_limits.depth ||
            std::any_of(active_layout_queries->begin(), active_layout_queries->end(),
                [&](const auto& active) { return active.second == kind && same_type(active.first, type); })) co_return nullptr;
        active_layout_queries->emplace_back(type, kind);
        struct Pop { std::vector<Query>& values; ~Pop() { values.pop_back(); } }
            pop{*active_layout_queries};
        const auto prepare_type = program.evaluation_prepare_type;
        if (prepare_type && !(co_await prepare_type.async(type, kind))) co_return nullptr;
        const auto prepare = program.evaluation_prepare_layout;
        if (prepare && !(co_await prepare.async(type, kind))) co_return nullptr;
        if (const auto cached = completed->find(program, type)) co_return cached;
        std::ostringstream output;
        Diagnostics quiet(output);
        auto seed = completed->seed(program);
        const bool extended = seed.has_value();
        auto layout = std::make_shared<hir::Module>(co_await hir::build_required_layout_context_async(
            program, options, *target, quiet, type, kind, std::move(seed).value_or(hir::Module{}), completed->proofs));
        if (quiet.errors() != 0) co_return nullptr;
        completed->retain(program, type, layout, extended);
        co_return layout;
    });
}

void print_targets() {
    for (const auto* target : all_targets()) {
        std::cout << target->architecture << "  triples:";
        for (const auto& entry : target->triple_prefixes) {
            std::cout << ' ' << entry.prefix
                      << (entry.prefix.ends_with('-') ? "*" : "-*");
        }
        std::cout << '\n';
    }
}

void print_abis(const CompilerOptions& options) {
    const auto* target = target_for_triple(options.target);
    if (!target) return;
    std::cout << target->architecture << " ABI registry for " << options.target << ":\n";
    const auto address_bits = target->address_bits(options.target);
    for (const auto& abi : model_registry().abis()) {
        // An entry that takes its width from the triple appears once.
        if (abi.architecture != target->architecture ||
            (abi.address_bits_from_triple && abi.address_bits != address_bits)) {
            continue;
        }
        std::cout << "  " << abi.canonical_name << "  aliases:";
        for (const auto& alias : abi.aliases) {
            // An alias that names another entry for this triple is not shown.
            if (find_abi(*target, alias, options.target) == &abi) {
                std::cout << ' ' << alias;
            }
        }
        if (!abi.interrupt.empty()) {
            std::cout << "  interrupt:";
            for (const auto& name : abi.interrupt) std::cout << ' ' << name;
        }
        std::cout << "  compilation-selectable: " << (abi.compilation_selectable ? "yes" : "no")
                  << "  function-selectable: " << (abi.function_selectable ? "yes" : "no")
                  << "  banks: " << abi.banks.size()
                  << "  rules: " << abi.rules.size() << '\n';
    }
    std::cout << "  default: " << target->default_abi(options.target) << '\n';
}

void print_models() {
    for (const auto& origin : model_registry().origins()) {
        std::cout << origin << '\n';
    }
    for (const auto& entry : model_registry().unwinds()) {
        const auto format = entry.format == UnwindFormat::Cfi ? "cfi" :
                            entry.format == UnwindFormat::Seh ? "seh" :
                            entry.format == UnwindFormat::Ehabi ? "ehabi" : "records";
        std::cout << "unwind " << entry.canonical_name << "  format: " << format
                  << "  source: " << entry.source << '\n';
    }
    for (const auto& debug : model_registry().debugs()) {
        std::cout << "debug " << debug.canonical_name
                  << "  format: dwarf  version: " << debug.version
                  << "  frame_section: "
                  << (debug.eh_frame ? "eh_frame" : "debug_frame")
                  << "  lines: " << (debug.lines ? "on" : "off")
                  << "  frames: " << (debug.frames ? "on" : "off")
                  << "  variables: " << (debug.variables ? "on" : "off")
                  << "  types: " << (debug.types ? "on" : "off")
                  << "  source: " << debug.source << '\n';
    }
}

void print_profiles() {
    for (const auto& profile : model_registry().profiles()) {
        std::cout << profile.canonical_name;
        if (profile.target) std::cout << "  target: " << *profile.target;
        if (profile.abi) std::cout << "  abi: " << *profile.abi;
        if (profile.mangling) {
            std::cout << "  mangling: " << *profile.mangling;
        }
        if (profile.optimization) {
            std::cout << "  optimization: " << *profile.optimization;
        }
        if (profile.unwind) std::cout << "  unwind: " << *profile.unwind;
        if (profile.debug) std::cout << "  debug: " << *profile.debug;
        if (profile.constructors) {
            std::cout << "  constructors: " << *profile.constructors;
        }
        if (profile.destructors) {
            std::cout << "  destructors: " << *profile.destructors;
        }
        std::cout << '\n';
        for (const auto& option : profile.options) {
            std::cout << "    " << option.name << " = "
                      << option_value_text(option.value) << '\n';
        }
        if (profile.tls_models) {
            std::cout << "    tls_models = [";
            bool first = true;
            for (const auto& model : *profile.tls_models) {
                if (!first) std::cout << ", ";
                std::cout << '"' << model << '"';
                first = false;
            }
            std::cout << "]\n";
        }
        for (const auto& known : profile.known_registers)
            std::cout << "    known_registers: " << known.name << '=' << known.value << '\n';
        std::cout << "    minimum_protection_unit = " << profile.minimum_protection_unit << '\n';
        using floating::Exception;
        const auto& environment = profile.floating_environment;
        std::string traps;
        for (const auto exception :
             {Exception::Invalid, Exception::DivideByZero, Exception::Overflow,
              Exception::Underflow, Exception::Inexact}) {
            if ((environment.traps & floating::exception_set(exception)) == 0) {
                continue;
            }
            if (!traps.empty()) traps += ", ";
            traps += floating::exception_name(exception);
        }
        if (!traps.empty()) std::cout << "    fp_traps = " << traps << '\n';
        if ((environment.traps &
             floating::exception_set(Exception::DenormalOperand)) != 0) {
            std::cout << "    fp_denormal_operand = trap\n";
        }
        if (environment.flush_denormal_results) {
            std::cout << "    fp_denormal_result = flush\n";
        }
    }
}

void print_manglings() {
    for (const auto& mangling : model_registry().manglings()) {
        std::cout << mangling.canonical_name
                  << "  rules: entity, label, generic\n";
    }
}

void print_inherits(const std::vector<std::string>& bases) {
    for (std::size_t index = 0; index < bases.size(); ++index) {
        std::cout << (index == 0 ? "  inherits: " : ", ") << bases[index];
    }
}

void print_optimizations() {
    for (const auto& optimization : model_registry().optimizations()) {
        std::cout << optimization.canonical_name;
        print_inherits(optimization.inherits);
        if (!optimization.targets.empty()) {
            std::cout << "  targets:";
            for (const auto& target : optimization.targets) {
                std::cout << ' ' << target;
            }
        }
        std::cout << '\n';
        for (const auto& option : optimization.options) {
            std::cout << "  " << option.name << " = "
                      << option_value_text(option.value) << '\n';
        }
    }
}

void print_cpus(const CompilerOptions& options) {
    const auto* target = target_for_triple(options.target);
    if (!target) return;
    for (const auto& cpu : model_registry().cpus()) {
        if (cpu.architecture != target->architecture) continue;
        const auto resolved = model_registry().resolve_cpu(*target, cpu);
        std::cout << cpu.canonical_name;
        print_inherits(cpu.first_inherits);
        std::cout << "  features: ";
        for (std::size_t index = 0; index < resolved.features.size();
             ++index) {
            std::cout << (index == 0 ? "" : ",") << resolved.features[index];
        }
        std::cout << "  issue_width: " << resolved.issue_width;
        if (resolved.function_alignment) {
            std::cout << "  function_alignment: " << *resolved.function_alignment;
        }
        std::cout << "  source: " << cpu.first_source << '\n';
        for (const auto& cache : resolved.caches) {
            std::cout << "  cache " << cache.name << "  level: " << cache.level
                      << "  kind: " << cache_kind_name(cache.kind)
                      << "  size: " << cache.size << "  line: " << cache.line
                      << "  ways: " << cache.ways
                      << "  fully_associative: " << (cache.fully_associative ? "yes" : "no")
                      << "  replacement: " << cache_replacement_name(cache.replacement) << '\n';
        }
        for (const auto& memory : resolved.memories) {
            std::cout << "  memory " << memory.name << "  size: " << memory.size;
            if (memory.address) std::cout << "  address: " << *memory.address;
            std::cout << "  holds: " << (memory.code ? "code" : "")
                      << (memory.code && memory.data ? "," : "")
                      << (memory.data ? "data" : "") << '\n';
        }
    }
}

bool print_costs(const CompilerOptions& options, Diagnostics& diagnostics) {
    const auto* target = target_for_triple(options.target);
    if (!target) return true;
    const auto subtarget = resolve_subtarget(*target, options, diagnostics);
    if (!subtarget) return false;
    std::cout << "cpu: " << subtarget->cpu() << "  tune: " << subtarget->tune()
              << "  issue_width: " << subtarget->issue_width() << '\n';
    std::vector<InstructionCostId> listing = target->cost_listing;
    if (listing.empty()) {
        for (std::size_t index = 0; index < target->instruction_costs.size();
             ++index) {
            listing.push_back(
                InstructionCostId{static_cast<std::uint16_t>(index)});
        }
    }
    for (const auto instruction : listing) {
        const auto& cost = subtarget->instruction_cost(instruction);
        std::cout << target->instruction_costs[instruction.value].name
                  << "  latency: ";
        if (cost.minimum_latency) std::cout << *cost.minimum_latency << '-';
        std::cout << cost.latency << "  issue: ";
        if (cost.minimum_issue) std::cout << *cost.minimum_issue << '-';
        std::cout << cost.issue
                  << "  available: " << (cost.available ? "yes" : "no")
                  << '\n';
    }
    return true;
}

void print_data_bases() {
    for (const auto& entry : model_registry().data_bases()) {
        std::cout << entry.canonical_name << "  base: " << entry.base
                  << "  sections:";
        for (std::size_t index = 0; index < entry.sections.size(); ++index) {
            std::cout << (index == 0 ? " " : ",") << entry.sections[index];
        }
        std::cout << "  max_size: " << entry.max_size << "  kinds:";
        std::string kinds;
        for (const auto& [name, enabled] :
             {std::pair{"writable", entry.writable},
              std::pair{"readonly", entry.readonly},
              std::pair{"literal", entry.literal}}) {
            if (enabled) {
                kinds += (kinds.empty() ? " " : ",") + std::string(name);
            }
        }
        std::cout << (kinds.empty() ? " none" : kinds)
                  << "  external: " << (entry.external ? "yes" : "no")
                  << "  source: " << entry.source << '\n';
    }
}

void print_init_tables() {
    for (const auto& entry : model_registry().init_tables()) {
        std::cout << entry.canonical_name << "  section: " << entry.section;
        if (entry.priority_section) {
            std::cout << "  priority_section: " << *entry.priority_section
                      << (entry.invert_priority ? " (inverted)" : "");
        }
        if (entry.abi) std::cout << "  abi: " << *entry.abi;
        std::cout << "  source: " << entry.source << '\n';
    }
}

void print_options(const CompilerOptions& options) {
    std::vector<const OptionDefinition*> definitions;
    for (const auto& definition : common_option_definitions()) {
        definitions.push_back(&definition);
    }
    if (const auto* target = target_for_triple(options.target)) {
        for (const auto& definition : target->options) {
            definitions.push_back(&definition);
        }
    }
    std::sort(definitions.begin(), definitions.end(),
              [](const OptionDefinition* left,
                 const OptionDefinition* right) {
                  return left->name < right->name;
              });
    for (const auto* definition : definitions) {
        const auto& category = options.print_options_category;
        if (category == "optimization" &&
            definition->category != OptionCategory::Optimization) {
            continue;
        }
        if (category == "common" &&
            (definition->name.starts_with("m.") ||
             definition->category == OptionCategory::Warning)) {
            continue;
        }
        if (category == "target" &&
            !definition->name.starts_with("m.")) {
            continue;
        }
        if (category == "warning" &&
            definition->category != OptionCategory::Warning) {
            continue;
        }
        const auto* resolved =
            find_resolved_option(options, definition->name);
        std::cout << definition->name
                  << "  type: " << option_type_text(*definition)
                  << "  value: "
                  << (resolved ? option_value_text(resolved->value)
                               : option_value_text(definition->default_value))
                  << "  origin: "
                  << (resolved ? option_origin_name(resolved->origin)
                               : "default")
                  << "  state: "
                  << (definition->implementation ==
                              OptionImplementation::Implemented
                          ? "implemented"
                          : "partial")
                  << "  presettable: "
                  << (definition->presettable ? "yes" : "no");
        if (resolved && resolved->source != "default") {
            std::cout << "  source: " << resolved->source;
        }
        if (!definition->enabled_by.empty()) {
            std::cout << "  enabled_by: ";
            for (std::size_t index = 0; index < definition->enabled_by.size(); ++index) {
                if (index != 0) std::cout << " or ";
                const auto& condition = definition->enabled_by[index];
                for (std::size_t name = 0; name < condition.size(); ++name)
                    std::cout << (name != 0 ? " and -W" : "-W") << condition[name].substr(2);
            }
        }
        std::cout << '\n';
    }
}

void print_attributes() {
    for (const auto attribute : core_attribute_names()) {
        std::cout << attribute << '\n';
    }
}

void print_registers(const CompilerOptions& options) {
    const auto* target = target_for_triple(options.target);
    if (!target) return;
    std::cout << target->architecture << " register registry for " << options.target << ":\n";
    for (const auto& reg : target->registers) {
        std::cout << "  " << reg.name << "  storage: " << reg.storage
                  << "  bits: " << reg.bits << "  class: " << reg.register_class
                  << "  feature: " << reg.feature;
        if (reg.address_capable) std::cout << "  address";
        std::cout << '\n';
    }
}

void print_keywords() {
    for (const auto keyword : core_keyword_names()) std::cout << keyword << '\n';
}

void print_target_instructions(const TargetInfo& target) {
    std::unordered_set<std::string> emitted;
    for (const auto& instruction : target.instructions) {
        std::ostringstream line;
        line << instruction.name << " instruction [" << instruction.feature;
        for (const auto feature : instruction.required_features) {
            line << ',' << feature;
        }
        for (const auto feature : instruction.forbidden_features) {
            line << ",!" << feature;
        }
        line << ']';
        if (instruction.privileged) line << " privileged";
        if (instruction.volatile_effect) line << " volatile";
        const auto text = std::move(line).str();
        if (emitted.insert(text).second) std::cout << text << '\n';
    }
}

void print_builtins(const CompilerOptions& options) {
    for (const auto& entry : core_expression_builtins())
        std::cout << entry.name << ' ' << entry.description << '\n';
    std::cout << "$::has_builtin query\n"
                 "$::has_intrinsic query\n"
                 "$::has_instruction query\n"
                 "$::has_patch_value query\n"
                 "$::has_patch_operand query\n"
                 "$::has_attribute query\n"
                 "$::has_feature query\n"
                 "$::has_extension query\n"
                 "$::has_abi query\n"
                 "$::has_mangling query\n"
                 "$::has_profile query\n"
                 "$::has_include query\n"
                 "$::language::version predefined macro\n"
                 "$::language::version_major predefined macro\n"
                 "$::language::version_minor predefined macro\n"
                 "$::source::file source-location macro\n"
                 "$::source::line source-location macro\n"
                 "$::target::triple predefined macro\n"
                 "$::target::abi predefined macro\n"
                 "$::target::mangling predefined macro\n"
                 "$::target::profile predefined macro\n"
                 "$::target::byte_bits predefined macro\n"
                 "$::target::pointer_bytes predefined macro\n"
                 "$::target::order_little predefined macro\n"
                 "$::target::order_big predefined macro\n"
                 "$::target::byte_order predefined macro\n"
                 "$::target::data_cache_line predefined macro\n";
    const auto* target = target_for_triple(options.target);
    if (!target) return;
    print_target_instructions(*target);
}

// Each instruction form of a table that models give: its mnemonic and
// operands, the features of which it needs any, its built-in, and what
// defines it.
void print_model_instructions(const TargetInfo& target) {
    const auto* table = model_registry().instruction_table(target.architecture);
    if (!table) return;
    for (std::size_t i = 0; i < table->size(); ++i) {
        const auto& entry = table->entry(i);
        if (entry.assembler_family()) continue;
        const auto& form = entry.is_alias() ? table->entry(entry.alias_entry) : entry;
        std::cout << entry.mnemonic;
        for (std::size_t index = 0; index < form.operands.size(); ++index) {
            std::cout << (index == 0 ? " " : ", ") << form.operands[index].spelling;
        }
        std::cout << "  [";
        if (form.features.empty()) std::cout << target.architecture;
        for (std::size_t index = 0; index < form.features.size(); ++index) {
            std::cout << (index == 0 ? "" : "|") << form.features[index];
        }
        for (const auto& feature : form.excludes) std::cout << ",!" << feature;
        std::cout << ']';
        if (entry.is_alias()) std::cout << "  alias of " << entry.alias;
        if (form.compressed) {
            const auto mode = form.compressed->mode == mips::IsaMode::Mips16 ? "mips16" : "micromips";
            std::cout << "  " << mode << ' ' << form.compressed->size * 8 << "-bit assembler form";
        } else if (!form.encoded) {
            std::cout << "  macro";
        } else if (entry.unexposed.empty()) {
            std::cout << "  " << entry.builtin;
        } else {
            // "has no built-in form: REASON"
            const auto colon = entry.unexposed.find(": ");
            std::cout << "  no built-in ("
                      << (colon == std::string::npos ? entry.unexposed
                                                     : entry.unexposed.substr(colon + 2))
                      << ')';
        }
        std::cout << "  source: " << entry.position() << '\n';
    }
}

void print_instructions(const CompilerOptions& options) {
    const auto* target = target_for_triple(options.target);
    if (!target) return;
    print_target_instructions(*target);
    print_model_instructions(*target);
}

void print_features(const CompilerOptions& options) {
    for (const auto feature : language_features(options))
        std::cout << "$::feature::" << feature << '\n';
    const auto* target = target_for_triple(options.target);
    if (!target || !subtarget_table_for(*target)) return;
    for (const auto& feature : subtarget_table_for(*target)->features) {
        std::cout << "$::feature::" << feature.name
                  << (feature.selectable ? " target extension [" : " CPU fact [")
                  << (resolved_target_feature(options, feature.name) ? "enabled" : "disabled")
                  << "]\n";
    }
}

std::filesystem::path default_output(const CompilerOptions& options) {
    auto output = options.inputs.empty() ? std::filesystem::path("a") : options.inputs.front().stem();
    switch (options.emit) {
    case EmitKind::Assembly: output += ".s"; break;
    case EmitKind::Object: output += ".o"; break;
    case EmitKind::LlvmTextDebug: output += ".ll"; break;
    case EmitKind::GimpleTextDebug:
    case EmitKind::GimpleRtlTextDebug: output += ".gimple.c"; break;
    case EmitKind::Preprocess: output += ".i"; break;
    case EmitKind::Link: output += ".exe"; break;
    }
    return output;
}

// An output path "-" names standard output.
bool standard_output(const std::optional<std::filesystem::path>& path) {
    return path && *path == "-";
}

bool write_output(const std::filesystem::path& path, std::string_view text,
                  std::string& error) {
    if (path != "-") return write_file(path, text, error);
#if defined(_WIN32)
    // Standard output keeps the bytes, as a file does.
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::cout.write(text.data(), static_cast<std::streamsize>(text.size()));
    std::cout.flush();
    if (std::cout) return true;
    error = "cannot write to standard output";
    return false;
}

// The output named by -o, unless that is standard output, where files
// written beside it take the name the output would have without -o.
std::filesystem::path output_file(const CompilerOptions& options) {
    return options.output && !standard_output(options.output)
        ? *options.output : default_output(options);
}

const VariableDecl* scalable_local(const Statement& statement) {
    if (statement.declaration && statement.declaration->type &&
        statement.declaration->type->kind == Type::Kind::Vector &&
        statement.declaration->type->scalable) {
        return statement.declaration.get();
    }
    for (const auto& child : statement.statements) {
        if (const auto* found = scalable_local(*child)) return found;
    }
    if (statement.first) {
        if (const auto* found = scalable_local(*statement.first)) return found;
    }
    if (statement.second) {
        if (const auto* found = scalable_local(*statement.second)) return found;
    }
    return nullptr;
}

void diagnose_codegen_ownership_gaps(const hir::Module& module,
                                     Diagnostics& diagnostics) {
    for (const auto& function : module.functions) {
        if (function.definition &&
            function.ownership == hir::BodyOwnership::ManagedAst) {
            if (const auto* local = function.definition->body
                                        ? scalable_local(
                                              *function.definition->body)
                                        : nullptr) {
                diagnostics.error(
                    local->location,
                    "scalable-vector values are not supported by the "
                    "selected target backend");
                continue;
            }
            diagnostics.error(
                function.location,
                "middle end could not lower function '" +
                    function.source_name + "' to managed or raw MIR");
        }
    }
}

void track_block_comment(std::string_view line, bool& inside) {
    for (std::size_t index = 0; index < line.size();) {
        if (inside) {
            if (index + 1 < line.size() && line[index] == '*' && line[index + 1] == '/') {
                inside = false;
                index += 2;
            } else ++index;
            continue;
        }
        if (index + 1 < line.size() && line[index] == '/' && line[index + 1] == '/') break;
        if (index + 1 < line.size() && line[index] == '/' && line[index + 1] == '*') {
            inside = true;
            index += 2;
            continue;
        }
        if (line[index] == '"' || line[index] == '\'') {
            const char quote = line[index++];
            while (index < line.size() && line[index] != quote) {
                if (line[index] == '\\' && index + 1 < line.size()) ++index;
                ++index;
            }
            if (index < line.size()) ++index;
            continue;
        }
        ++index;
    }
}

// Identifies one file among dependencies; never written to output.
std::string unit_occurrence(std::string path,
                            std::unordered_map<std::string, unsigned>& counts) {
    const auto ordinal = ++counts[path];
    if (ordinal == 1) return path;
    return path + '\x1f' + std::to_string(ordinal);
}

std::string source_unit_marker(std::string_view unit) {
    std::ostringstream output;
    output << "#$::source::unit " << std::quoted(std::string(unit)) << '\n';
    return output.str();
}

constexpr std::string_view column_marker = "/*@c ";

std::string with_line_markers(std::string_view source,
                              const std::vector<SourceLocation>& origins,
                              const std::vector<ColumnOrigin>& columns,
                              const std::filesystem::path& primary) {
    std::istringstream input{std::string(source)};
    std::ostringstream output;
    std::string line;
    std::string previous;
    unsigned previous_line = 0;
    bool inside_comment = false;
    std::size_t index = 0;
    auto column = columns.begin();
    while (std::getline(input, line)) {
        const auto origin = index < origins.size() ? presumed_location(origins[index]) : SourceLocation{};
        const auto path = origin.file ? origin.file->filename() : primary.generic_string();
        const auto number = origin.file ? origin.line : static_cast<unsigned>(index + 1);
        if (!inside_comment &&
            (index == 0 || path != previous || number != previous_line + 1))
            output << "#line " << number << ' ' << quote_source_filename(path) << '\n';
        bool marked = false;
        for (; column != columns.end() && column->line == index + 1; ++column) {
            if (inside_comment) continue;
            const auto written = presumed_location(column->origin);
            const auto name = written.file->filename();
            if (!marked && !column->expansion && written.column == column->column &&
                written.line == number && name == path) continue;
            output << (marked ? std::string_view(" ") : column_marker) << column->column;
            if (column->expansion) output << '!';
            if (written.column != column->column) output << ':' << written.column;
            if (written.line != number) output << '@' << written.line;
            if (name != path) output << ' ' << quote_source_filename(name, true);
            marked = true;
        }
        if (marked) output << "*/";
        output << line << '\n';
        if (!inside_comment) {
            previous = path;
            previous_line = number;
        }
        track_block_comment(line, inside_comment);
        ++index;
    }
    return output.str();
}

bool consume_marker_number(std::string_view& text, unsigned& number) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    if (error != std::errc{} || number == 0) return false;
    text.remove_prefix(static_cast<std::size_t>(end - text.data()));
    return true;
}

std::optional<std::string> consume_marker_filename(std::string_view& text) {
    text.remove_prefix(1); // Space before the opening quote.
    for (std::size_t end = 1; end < text.size(); ++end) {
        if (text[end] == '\\') ++end;
        else if (text[end] == '"') {
            const auto filename = decode_string_literal(text.substr(0, end + 1));
            text.remove_prefix(end + 1);
            return filename;
        }
    }
    return {};
}

bool read_column_marker(SourceManager& sources, std::string_view text, unsigned line,
                        SourceLocation logical, std::vector<ColumnOrigin>& columns) {
    unsigned previous = 0;
    for (;;) {
        ColumnOrigin column{line, 0, logical, false};
        if (!consume_marker_number(text, column.column) || column.column <= previous) return false;
        column.origin.column = column.column;
        if (text.starts_with('!')) {
            column.expansion = true;
            text.remove_prefix(1);
        }
        if (text.starts_with(':')) {
            text.remove_prefix(1);
            if (!consume_marker_number(text, column.origin.column)) return false;
        }
        if (text.starts_with('@')) {
            text.remove_prefix(1);
            if (!consume_marker_number(text, column.origin.line)) return false;
        }
        if (text.starts_with(" \"")) {
            const auto filename = consume_marker_filename(text);
            if (!filename) return false;
            column.origin.file = sources.line_filename(*filename);
        }
        columns.push_back(column);
        previous = column.column;
        if (text.empty()) return true;
        if (!text.starts_with(' ')) return false;
        text.remove_prefix(1);
    }
}

std::string without_line_markers(SourceManager& sources, const SourceFile& source,
                                 std::vector<SourceLocation>& origins,
                                 std::vector<SourceUnitRange>& units,
                                 std::vector<ColumnOrigin>& columns,
                                 std::string unit,
                                 Diagnostics& diagnostics) {
    std::istringstream input(source.text);
    std::ostringstream output;
    std::unordered_map<std::string, unsigned> unit_counts;
    const SourceFile* logical = &source;
    unsigned logical_line = 1;
    unsigned physical_line = 0;
    bool inside_comment = false;
    std::string line;
    while (std::getline(input, line)) {
        ++physical_line;
        if (!inside_comment && line.starts_with("#$::source::unit")) {
            std::istringstream marker(line.substr(16));
            marker >> std::ws;
            std::string path;
            if (marker.peek() == '"') marker >> std::quoted(path);
            marker >> std::ws;
            if (!marker || !marker.eof() || path.empty()) {
                diagnostics.error({&source, 0, physical_line, 1},
                                  "malformed preprocessed source-unit boundary");
            } else unit = unit_occurrence(std::move(path), unit_counts);
            continue;
        }
        if (!inside_comment && line.starts_with("#line") &&
            (line.size() == 5 ||
             std::isspace(static_cast<unsigned char>(line[5])) != 0)) {
            const auto control = parse_line_control(std::string_view(line).substr(5),
                                                    std::numeric_limits<unsigned>::max());
            if (!control) {
                diagnostics.error({&source, 0, physical_line, 1},
                                  "malformed preprocessed #line marker");
                continue;
            }
            if (control->filename) logical = sources.line_filename(*control->filename);
            logical_line = control->number;
            continue;
        }
        std::string_view text = line;
        const auto first_column = columns.size();
        if (!inside_comment && text.starts_with(column_marker)) {
            const auto end = text.find("*/", column_marker.size());
            if (end == std::string_view::npos ||
                !read_column_marker(sources, text.substr(column_marker.size(), end - column_marker.size()),
                    static_cast<unsigned>(origins.size() + 1), {logical, 0, logical_line, 1}, columns)) {
                diagnostics.error({&source, 0, physical_line, 1},
                                  "malformed preprocessed column marker");
                columns.resize(first_column);
            } else text.remove_prefix(end + 2);
        }
        if (columns.size() != first_column && columns.back().column > text.size())
            diagnostics.error({&source, 0, physical_line, 1},
                              "preprocessed column marker beyond the end of its source line");
        output << text << '\n';
        origins.push_back({logical, 0, logical_line, 1});
        if (units.empty() || units.back().name != unit)
            units.push_back({origins.size(), unit});
        else
            units.back().last_line = origins.size();
        track_block_comment(text, inside_comment);
        if (logical_line != std::numeric_limits<unsigned>::max()) ++logical_line;
    }
    return output.str();
}

bool preprocess_inputs(const CompilerOptions& options, SourceManager& sources,
                       Diagnostics& diagnostics, std::vector<std::string>& outputs,
                       std::vector<std::vector<std::filesystem::path>>& dependencies,
                       std::vector<const SourceFile*>& preprocessed_sources,
                       bool compiler) {
    const bool emit_preprocessed = !compiler || options.emit == EmitKind::Preprocess;
    struct Input {
        const SourceFile* source{};
        std::vector<std::filesystem::path> dependencies;
        std::string serialized;
    };
    std::unordered_map<std::string, unsigned> unit_counts;
    EmbedSnapshots snapshots;
    const auto preprocess = [&](std::size_t index, const std::string& unit,
                                SourceManager& files, Diagnostics& messages) {
        const auto& input = options.inputs[index];
        Input result;
        std::vector<SourceLocation> line_origins;
        std::vector<SourceUnitRange> line_units;
        if (input.extension() == ".i") {
            std::string error;
            const auto* written = files.load(input, error);
            if (!written) messages.command_error(error);
            else {
                if (emit_preprocessed) result.serialized = written->text;
                std::vector<ColumnOrigin> columns;
                auto source = without_line_markers(files, *written,
                                                   line_origins, line_units, columns,
                                                   unit_occurrence(unit, unit_counts),
                                                   messages);
                result.source = files.add(input, std::move(source), {}, {},
                                          std::move(line_origins), std::move(line_units),
                                          std::move(columns));
                result.dependencies.push_back(input);
            }
        } else {
            Preprocessor preprocessor(files, messages, options.input_groups.empty()
                ? options : options.for_group(options.input_groups[index]));
            auto source = preprocessor.process(input);
            result.dependencies = preprocessor.dependencies();
            auto& lines = preprocessor.output_line_locations();
            auto& columns = preprocessor.output_column_origins();
            if (emit_preprocessed)
                result.serialized = with_line_markers(source, lines, columns, input);
            if (!lines.empty()) line_units.push_back({lines.size(), unit});
            // The source manager retains every input's line and column
            // maps throughout the group, including repeated headers.
            if (options.inputs.size() > 1) {
                lines.shrink_to_fit();
                columns.shrink_to_fit();
            }
            result.source = files.add(input, std::move(source), {}, {},
                                      std::move(lines), std::move(line_units),
                                      std::move(columns));
        }
        return result;
    };
    const auto publish = [&](Input result, const std::string& unit) {
        if (!result.source) return;
        if (emit_preprocessed) {
            if (options.inputs.size() > 1)
                result.serialized.insert(0, source_unit_marker(unit));
            outputs.push_back(std::move(result.serialized));
        }
        if (diagnostics.errors() == 0) {
            auto embedded = discover_embeds(sources, *result.source,
                result.source->line_origins, options, diagnostics,
                options.dependency_mode != DependencyMode::None ||
                (compiler && options.emit != EmitKind::Preprocess), &snapshots);
            result.source = embedded.source;
            if (!embedded.dependencies.empty()) {
                std::unordered_set<std::string> seen;
                for (const auto& path : result.dependencies)
                    seen.insert(sources.identity(path));
                for (const auto& path : embedded.dependencies)
                    if (seen.insert(sources.identity(path)).second)
                        result.dependencies.push_back(path);
            }
        }
        dependencies.push_back(std::move(result.dependencies));
        preprocessed_sources.push_back(result.source);
    };
    const auto serial = [&](std::size_t first) {
        for (auto index = first; index < options.inputs.size(); ++index) {
            const auto& input = options.inputs[index];
            // Unit identity uses the mapped spelling of the primary input.
            const auto unit = mapped_source_path(options, input);
            publish(preprocess(index, input.extension() == ".i"
                ? unit : unit_occurrence(unit, unit_counts), sources, diagnostics), unit);
        }
    };

    const auto workers = worker_count(options.inputs.size(), options.jobs);
    // A .i input can contain several source-unit markers and counts them locally.
    if (!compiler || workers < 2 || diagnostics.errors() != 0 ||
        std::ranges::any_of(options.inputs, [](const auto& input) {
            return input.extension() == ".i";
        })) {
        serial(0);
        return diagnostics.errors() == 0;
    }

    struct PendingInput {
        std::string unit;
        std::string occurrence;
        Input result;
        DiagnosticBuffer messages;
    };
    std::vector<PendingInput> pending(options.inputs.size());
    for (std::size_t index = 0; index < pending.size(); ++index) {
        auto& entry = pending[index];
        entry.unit = mapped_source_path(options, options.inputs[index]);
        entry.occurrence = unit_occurrence(entry.unit, unit_counts);
    }
    std::vector<std::unique_ptr<SourceManager>> files(workers);
    run_jobs(workers, options.jobs, [&](std::size_t worker) {
        auto& manager = files[worker];
        manager = std::make_unique<SourceManager>(sources);
        for (auto index = worker; index < pending.size(); index += workers) {
            auto& entry = pending[index];
            Diagnostics messages(diagnostics, entry.messages);
            messages.defer_warning_errors(!emit_preprocessed &&
                                          options.dependency_mode != DependencyMode::Only);
            entry.result = preprocess(index, entry.occurrence, *manager, messages);
        }
    });
    for (auto& manager : files) sources.retain_files(*manager);
    for (std::size_t index = 0; index < pending.size(); ++index) {
        if (diagnostics.errors() != 0) {
            // An earlier error suppresses expansion of the later primary inputs.
            unit_counts.clear();
            for (std::size_t previous = 0; previous < index; ++previous)
                ++unit_counts[pending[previous].unit];
            serial(index);
            break;
        }
        auto& entry = pending[index];
        entry.messages.replay(diagnostics);
        publish(std::move(entry.result), entry.unit);
    }
    return diagnostics.errors() == 0;
}

std::vector<const SourceFile*> split_source_units(
    SourceManager& sources, const SourceFile& source) {
    if (source.line_units.size() < 2) return {&source};
    std::vector<const SourceFile*> result;
    std::size_t begin_line = 0;
    for (const auto& unit : source.line_units) {
        const auto end_line = unit.last_line;
        const auto begin = source.line_starts[begin_line];
        const auto end = source.line_starts[end_line];
        const auto first = static_cast<std::ptrdiff_t>(begin_line);
        const auto last = static_cast<std::ptrdiff_t>(end_line);
        std::vector<SourceTokenOrigin> origins;
        for (const auto& token : source.token_origins) {
            if (token.begin < begin || token.end > end) continue;
            auto shifted = token;
            shifted.begin -= begin;
            shifted.end -= begin;
            origins.push_back(std::move(shifted));
        }
        std::vector<ColumnOrigin> columns;
        for (auto column : source.column_origins) {
            if (column.line <= begin_line || column.line > end_line) continue;
            column.line -= static_cast<unsigned>(begin_line);
            columns.push_back(column);
        }
        result.push_back(sources.add(source.path,
            source.text.substr(begin, end - begin), {}, std::move(origins),
            std::vector<SourceLocation>(source.line_origins.begin() + first,
                                        source.line_origins.begin() + last),
            {{end_line - begin_line, unit.name}},
            std::move(columns)));
        begin_line = end_line;
    }
    return result;
}

using ModuleOutputs = std::map<std::string, std::filesystem::path, std::less<>>;

bool serializer(EmitKind kind) {
    return kind == EmitKind::LlvmTextDebug || kind == EmitKind::GimpleTextDebug ||
           kind == EmitKind::GimpleRtlTextDebug;
}

// Separate text modules have no object container. A named output can select
// a module path; plain -o selects the default group or the sole module.
ModuleOutputs module_outputs(const CompilerOptions& options, Diagnostics& diagnostics) {
    ModuleOutputs outputs;
    if (options.dependency_mode == DependencyMode::Only || !serializer(options.emit) ||
        std::ranges::all_of(options.input_groups, [](const auto& name) { return name.empty(); }))
        return outputs;
    const auto suffix = options.emit == EmitKind::LlvmTextDebug ? ".ll" : ".gimple.c";
    for (std::size_t i = 0; i < options.inputs.size(); ++i) {
        const auto& name = options.input_groups[i];
        outputs.try_emplace(name, (name.empty() ? options.inputs[i].stem().string() : name) + suffix);
    }
    auto primary = outputs.size() == 1 ? outputs.begin() : outputs.find("");
    if (options.output) {
        if (primary == outputs.end()) {
            diagnostics.command_error("use -o GROUP=FILE to select an output for one of several named modules");
            return {};
        }
        primary->second = *options.output;
    }
    std::set<std::filesystem::path> paths;
    const auto claim = [&](const std::filesystem::path& path) {
        if (!paths.insert(path_identity(std::filesystem::absolute(path))).second)
            diagnostics.command_error("multiple outputs use '" + path.string() + "'");
    };
    for (const auto& [name, path] : options.named_outputs) {
        auto module = outputs.find(name);
        if (module == outputs.end()) claim(path);
        else if (module == primary && options.output)
            diagnostics.command_error("two output paths for module '" + name + "'");
        else module->second = path;
    }
    for (const auto& [name, path] : outputs) claim(path);
    return outputs;
}

// cpp writes one rule per input; cc writes one rule for the single output of
// its group, whose prerequisites are those of every input.
std::string dependency_text(
    const CompilerOptions& options, SourceManager& sources,
    const std::vector<std::vector<std::filesystem::path>>& dependencies,
    bool compiler, const ModuleOutputs& modules) {
    std::vector<std::vector<std::filesystem::path>> rules;
    if (!compiler) {
        rules = dependencies;
    } else {
        std::unordered_set<std::string> seen;
        auto& group = rules.emplace_back();
        for (const auto& input : dependencies)
            for (const auto& path : input)
                if (seen.insert(sources.identity(path)).second) group.push_back(path);
        for (const auto& path : options.response_files)
            if (seen.insert(sources.identity(path)).second) group.push_back(path);
        if (options.whole_program &&
            (options.emit != EmitKind::Preprocess || options.dependency_mode == DependencyMode::Only))
            for (const auto& path : options.whole_program_exports)
                if (seen.insert(sources.identity(path)).second) group.emplace_back(path);
    }
    std::ostringstream output;
    for (std::size_t index = 0; index < rules.size(); ++index) {
        if (!options.dependency_targets.empty()) {
            for (std::size_t target = 0; target < options.dependency_targets.size(); ++target) {
                if (target != 0) output << ' ';
                const auto& spelling = options.dependency_targets[target];
                output << (spelling.quote ? make_escape(spelling.spelling)
                                          : spelling.spelling);
            }
        } else {
            // The files that cc writes: its output, unless a script writes
            // only declared outputs, and the declared outputs.
            std::vector<std::filesystem::path> targets;
            if (!modules.empty()) {
                for (const auto& [name, path] : modules) targets.push_back(path);
            } else if (!compiler || options.emit != EmitKind::Link || options.named_outputs.empty()) {
                auto target = options.inputs[index].stem();
                target += ".o";
                if (compiler && options.dependency_mode == DependencyMode::Alongside &&
                    options.output && !standard_output(options.output) &&
                    options.emit != EmitKind::Preprocess)
                    target = *options.output;
                targets.push_back(std::move(target));
            }
            if (compiler)
                for (const auto& named : options.named_outputs)
                    if (!modules.contains(named.first)) targets.push_back(named.second);
            for (std::size_t target = 0; target < targets.size(); ++target)
                output << (target != 0 ? " " : "") << make_escape(targets[target].generic_string());
        }
        output << ':';
        for (const auto& path : rules[index])
            output << ' ' << make_escape(path.generic_string());
        output << '\n';
    }
    if (options.dependency_phony_targets) {
        std::unordered_set<std::string> seen;
        for (const auto& input : options.inputs) seen.insert(sources.identity(input));
        for (const auto& rule : rules)
            for (const auto& path : rule)
                if (seen.insert(sources.identity(path)).second)
                    output << make_escape(path.generic_string()) << ":\n";
    }
    return output.str();
}

bool emit_dependencies(
    const CompilerOptions& options, SourceManager& sources,
    const std::vector<std::vector<std::filesystem::path>>& dependencies,
    bool compiler, Diagnostics& diagnostics, const ModuleOutputs& modules = {}) {
    if (options.dependency_mode == DependencyMode::None) return true;
    const auto content = dependency_text(options, sources, dependencies, compiler, modules);
    std::optional<std::filesystem::path> path = options.dependency_file;
    if (!path && options.dependency_mode == DependencyMode::Only)
        path = options.output;
    if (!path && options.dependency_mode == DependencyMode::Alongside) {
        if (options.output && !standard_output(options.output)) path = *options.output;
        else path = options.inputs.front().stem();
        path->replace_extension(".d");
    }
    if (path && options.dependency_mode == DependencyMode::Alongside) {
        for (const auto& [name, module] : modules) {
            if (path_identity(std::filesystem::absolute(*path)) ==
                path_identity(std::filesystem::absolute(module))) {
                diagnostics.command_error("module output and dependency file must be different paths");
                return false;
            }
        }
    }
    if (path && options.output &&
        options.dependency_mode == DependencyMode::Alongside) {
        std::error_code dependency_error, source_error;
        const auto dependency_identity =
            std::filesystem::weakly_canonical(*path, dependency_error);
        const auto source_identity =
            std::filesystem::weakly_canonical(*options.output, source_error);
        if (!dependency_error && !source_error &&
            dependency_identity == source_identity) {
            diagnostics.command_error(
                "source output and dependency file must be different paths");
            return false;
        }
    }
    if (!path) path = "-";
    std::string error;
    if (!write_output(*path, content, error)) {
        diagnostics.command_error(error);
        return false;
    }
    return true;
}

int run_cpp(int argc, char** argv, Diagnostics& diagnostics, CompilerOptions& options) {
    if (!parse_cpp_options(argc, argv, options, diagnostics)) return 1;
    if (options.show_help) { print_cpp_help(); return 0; }
    if (options.show_version) { print_version(); return 0; }
    if (!configure_models(options, diagnostics)) return 1;
    diagnostics.set_warning_policy(warning_policy(options));
    if (options.inputs.empty()) {
        diagnostics.command_error("no input files");
        return 1;
    }
    SourceManager sources;
    std::vector<std::string> outputs;
    std::vector<std::vector<std::filesystem::path>> dependencies;
    std::vector<const SourceFile*> preprocessed_sources;
    if (!preprocess_inputs(options, sources, diagnostics, outputs, dependencies,
                           preprocessed_sources, false)) return 1;
    if (!emit_dependencies(options, sources, dependencies, false, diagnostics)) return 1;
    if (options.dependency_mode == DependencyMode::Only) return 0;
    std::ostringstream joined;
    for (const auto& output : outputs) joined << output;
    std::string error;
    if (!write_output(options.output.value_or("-"), joined.str(), error)) {
        diagnostics.command_error(error);
        return 1;
    }
    return 0;
}

struct LoweredGroup {
    data::Module data;
    mir::RawModule raw;
    mir::ManagedModule managed;
};

// One compilation group of a cc command and what compiling it builds. The
// group's closures borrow these members, so a group never moves.
struct CompilationGroup {
    std::string name;
    CompilerOptions options;
    std::vector<const SourceFile*> units;
    Program program;
    GenericPointerResolver pointer_resolver;
    data::ConstantAddressContext constant_addresses;
    EvaluationLayoutInstaller install_layout;
    std::optional<hir::Module> hir;
    std::optional<LoweredGroup> lowered;
    LayoutQuery size_of;
    LayoutQuery align_of;
    // The number of sections in a named group's assembly.
    std::size_t sections{};
};

// Disjoint arithmetic progressions let each source unit number its cells
// independently. Copies of a managed site keep their original identity.
bool number_patch_sites(const hir::Module& hir, mir::ManagedModule& managed, mir::RawModule& raw,
                        std::size_t units, std::size_t groups, unsigned group, Diagnostics& diagnostics) {
    if (units == 1) return true;
    // Compiler-created units follow the primary inputs, one lane per group.
    std::vector<std::uint64_t> next(units + groups + 1);
    std::iota(next.begin(), next.end(), std::uint64_t{0});
    const auto assign = [&](std::uint32_t& id, const hir::Function& function) {
        const auto unit = function.unit_index < units ? function.unit_index : units + group;
        auto& number = next[unit];
        if (number > std::numeric_limits<std::uint32_t>::max()) {
            diagnostics.error(function.location, "too many patch sites for one object");
            return false;
        }
        id = static_cast<std::uint32_t>(number);
        number += next.size();
        return true;
    };
    std::unordered_map<std::uint32_t, std::uint32_t> sites;
    for (auto& function : managed.functions) {
        for (auto& value : function.values) {
            if (value.kind != mir::ValueKind::PatchValue) continue;
            auto [site, fresh] = sites.try_emplace(value.rare->patch_id);
            if (fresh && !assign(site->second, hir.function(function.source))) return false;
            value.rare.edit().patch_id = site->second;
        }
    }
    // Raw immediate fields have a separate label namespace.
    std::iota(next.begin(), next.end(), std::uint64_t{0});
    for (auto& function : raw.functions)
        for (auto& block : function.blocks)
            for (auto& instruction : block.instructions)
                for (auto& operand : instruction.operands)
                    if (operand.kind == mir::Operand::Kind::Immediate && operand.immediate.patch &&
                        !assign(operand.immediate.patch_id, hir.function(function.source))) return false;
    return true;
}

// The directives that open the sections of a named group, each once, in the
// order of its assembly.
std::vector<std::string> group_sections(std::string_view assembly, std::uint32_t group) {
    const auto own = ",unique," + std::to_string(group);
    std::vector<std::string> result;
    std::unordered_set<std::string_view> seen;
    while (!assembly.empty()) {
        const auto line = assembly.substr(0, assembly.find('\n'));
        assembly.remove_prefix(std::min(line.size() + 1, assembly.size()));
        if (line.starts_with(".section ") && line.ends_with(own) && seen.insert(line).second)
            result.emplace_back(line);
    }
    return result;
}

// The labels at the start of a named group's sections, which the table
// refers to: each section opened once before the group's code.
std::string group_preamble(std::span<const std::string> sections, std::uint32_t group) {
    std::string result;
    for (std::size_t index = 0; index < sections.size(); ++index)
        result += sections[index] + "\n.Lcross.group." + std::to_string(group) + '.' + std::to_string(index) + ":\n";
    return result;
}

// The .cross.groups section, in the object's byte order: a header (version,
// group count, entry count, string offset), each group's name offset, then
// for each section of a named group its group index and an address-sized
// word relocated against the section's start, then the names.
std::string group_table(const std::vector<std::unique_ptr<CompilationGroup>>& groups,
                        unsigned address_bytes) {
    std::vector<const CompilationGroup*> named;
    std::size_t entries = 0;
    for (const auto& group : groups) {
        if (group->name.empty()) continue;
        named.push_back(group.get());
        entries += group->sections;
    }
    const auto align = [&](std::size_t offset) {
        return (offset + address_bytes - 1) / address_bytes * address_bytes;
    };
    const auto entry_bytes = align(4) + address_bytes;
    std::ostringstream table;
    table << ".section .cross.groups,\"e\",@progbits\n.p2align "
          << std::countr_zero(address_bytes) << "\n.4byte 1\n.4byte " << named.size()
          << "\n.4byte " << entries << "\n.4byte "
          << align(16 + 4 * named.size()) + entries * entry_bytes << '\n';
    std::size_t name_offset = 0;
    for (const auto* group : named) {
        table << ".4byte " << name_offset << '\n';
        name_offset += group->name.size() + 1;
    }
    table << ".p2align " << std::countr_zero(address_bytes) << '\n';
    for (std::size_t index = 0; index < named.size(); ++index) {
        for (std::size_t section = 0; section < named[index]->sections; ++section) {
            table << ".4byte " << index << '\n';
            if (address_bytes > 4) table << ".zero " << address_bytes - 4 << '\n';
            table << (address_bytes == 8 ? ".8byte" : ".4byte") << " .Lcross.group."
                  << named[index]->options.section_group << '.' << section << '\n';
        }
    }
    for (const auto* group : named) table << ".asciz \"" << group->name << "\"\n";
    return table.str();
}

struct SourceNameRecord {
    std::string link;
    std::string source;
    bool comdat;
};

std::string source_name_table(const std::vector<SourceNameRecord>& names, unsigned address_bytes) {
    if (names.empty()) return {};
    const auto align = std::countr_zero(address_bytes);
    std::ostringstream table;
    table << ".section .cross.names,\"e\",@progbits\n.p2align " << align
          << "\n.4byte 1\n.4byte " << names.size() << '\n';
    for (std::size_t i = 0; i < names.size(); ++i) {
        const auto& [link, source, comdat] = names[i];
        const auto symbol = assembly_symbol(ObjectFormat::Elf, link);
        auto reference = symbol;
        // A local reference stays with the definition when a partial link
        // resolves a global symbol to a different input. COMDAT records
        // follow the winning definition of their shared global symbol.
        if (!comdat) {
            reference = ".Lcross.name." + std::to_string(i);
            table << ".set " << reference << ',' << symbol << '\n';
        }
        table << (address_bytes == 8 ? ".8byte " : ".4byte ") << reference << '\n'
              << ".asciz " << std::quoted(link) << "\n.asciz " << std::quoted(source)
              << "\n.p2align " << align << '\n';
    }
    return table.str();
}

// A global symbol may be defined by one group only, as by one object.
bool check_group_symbols(const std::vector<std::unique_ptr<CompilationGroup>>& groups,
                         Diagnostics& diagnostics) {
    struct Definition { const CompilationGroup* group; SourceLocation location; };
    std::unordered_map<std::string, Definition> defined;
    const auto define = [&](const CompilationGroup& group, const std::string& symbol,
                            SourceLocation location) {
        const auto [found, inserted] = defined.try_emplace(symbol, Definition{&group, location});
        if (inserted || found->second.group == &group) return;
        const auto spelling = [](const CompilationGroup& owner) {
            return owner.name.empty() ? std::string("the default group") : "group '" + owner.name + "'";
        };
        diagnostics.error(location, "global symbol '" + symbol + "' is defined in " + spelling(group) +
                                        " and in " + spelling(*found->second.group));
        diagnostics.note(found->second.location, "first defined here");
    };
    std::unordered_map<std::string, const hir::Function*> declarations;
    for (const auto& group : groups) {
        const auto& module = *group->hir;
        for (const auto& function : module.functions) {
            if (function.linkage != Linkage::Global) continue;
            const auto [first, inserted] = declarations.try_emplace(function.link_symbol, &function);
            const auto specified = [](const hir::Function& f) {
                return !f.declarations.empty() && f.declarations.front()->attribute("target");
            };
            if (!inserted && (first->second->target_override != function.target_override ||
                              specified(*first->second) != specified(function))) {
                diagnostics.error(function.location, "conflicting target attributes for '" + function.source_name + "'");
                diagnostics.note(first->second->location, "other declaration is here");
                return false;
            }
            if (function.definition || function.alias_target)
                define(*group, function.link_symbol, function.location);
        }
        for (const auto& object : module.objects)
            if (object.linkage == Linkage::Global && (object.definition || object.alias_target))
                define(*group, object.link_symbol, object.location);
        for (const auto& label : module.labels)
            if (label.is_global && label.definition)
                define(*group, label.link_symbol, label.location);
    }
    return diagnostics.errors() == 0;
}

bool read_whole_program_exports(const CompilerOptions& options,
                                std::unordered_set<std::string>& exports,
                                Diagnostics& diagnostics) {
    exports.insert(default_entry_symbol);
    for (const auto& path : options.whole_program_exports) {
        std::ifstream input(path, std::ios::binary);
        if (input) {
            for (std::string name; std::getline(input, name);) {
                if (!name.empty() && name.back() == '\r') name.pop_back();
                if (!name.empty()) exports.insert(std::move(name));
            }
            if (input.eof() && !input.bad()) continue;
        }
        diagnostics.command_error("cannot read whole-program exports file '" + path + "'");
        return false;
    }
    return true;
}

template<class Entity>
bool whole_program_exported(const Entity& entity) {
    return entity.weak || entity.alias_target || entity.weakref_target ||
           entity.visibility != hir::SymbolVisibility::Default ||
           std::ranges::any_of(entity.declarations, [](const auto* declaration) {
               return std::ranges::any_of(declaration->attributes, [](const auto& attribute) {
                   return attribute.name == "export" ||
                          attribute.name == "used" || attribute.name == "retain";
               });
           });
}

// Apply after code liveness so omitting literal storage cannot also drop
// functions that its initialization happened to reference.
void discard_unused_compound_literals(hir::Module& hir, data::Module& data,
                                      const mir::ManagedModule& managed, const mir::RawModule& raw) {
    const auto compound = [&](const data::Object& object) {
        const auto* declaration = hir.object(object.source).definition;
        return declaration && declaration->compound_literal;
    };
    if (std::ranges::none_of(data.objects, compound)) return;

    std::vector<bool> live(hir.objects.size());
    std::vector<hir::ObjectId> work;
    const auto keep = [&](hir::ObjectId id) {
        if (live[id.value]) return;
        live[id.value] = true;
        work.push_back(id);
    };
    const auto address = [&](const data::AddressConstant& value) {
        if (value.object) keep(*value.object);
    };
    for (const auto& object : data.objects)
        if (!compound(object)) keep(object.source);
    for (const auto id : raw.object_references) keep({id});
    for (const auto id : raw.object_definitions) keep({id});
    for (const auto id : managed.object_definitions) keep({id});
    for (const auto& function : managed.functions)
        for (const auto& block : function.blocks)
            for (const auto id : block.values) {
                const auto& value = function.values[id.value];
                if (value.object) keep(*value.object);
                if (value.rare->patch_sink) keep(value.rare->patch_sink->object);
                if (value.rare->patch_initial_address) address(*value.rare->patch_initial_address);
            }
    while (!work.empty()) {
        const auto* object = data.find(work.back());
        work.pop_back();
        if (!object) continue;
        if (object->address) address(*object->address);
        for (const auto& relocation : object->relocations) address(relocation.address);
    }
    if (std::erase_if(data.objects, [&](const data::Object& object) {
            if (live[object.source.value]) return false;
            hir.objects[object.source.value].discarded = true;
            data.object_indices.erase(object.source.value);
            return true;
        }))
        for (std::size_t i = 0; i < data.objects.size(); ++i)
            data.object_indices.at(data.objects[i].source.value) = i;
}

void internalize_whole_program(
    const std::vector<std::unique_ptr<CompilationGroup>>& groups,
    std::unordered_set<std::string>& exports) {
    // Collect link references while all groups still have their original
    // linkage. Declarations alone need no symbol, nor do references of
    // functions that their own group never uses.
    for (const auto& group : groups) {
        auto& module = *group->hir;
        auto& [data, raw, managed] = *group->lowered;
        mir::discard_unreferenced_functions(managed, module, data);
        const auto reference = [&](const auto& entity) {
            if ((!entity.definition && entity.linkage != Linkage::Static) ||
                entity.weakref_target)
                exports.insert(entity.link_symbol);
        };
        const auto reference_object = [&](hir::ObjectId id) {
            reference(module.object(id));
        };
        const auto reference_label = [&](hir::LabelId id) {
            const auto& label = module.labels[id.value];
            if (!label.definition && label.is_global) exports.insert(label.link_symbol);
        };
        const auto reference_address = [&](const data::AddressConstant& address) {
            if (address.function) reference(module.function(*address.function));
            if (address.label) reference_label(*address.label);
            if (address.object) reference_object(*address.object);
        };
        const auto keep_alias_target = [&](const auto& entity) {
            if (entity.alias_target) exports.insert(*entity.alias_target);
            if (entity.weakref_target) exports.insert(*entity.weakref_target);
        };
        for (const auto& function : module.functions) keep_alias_target(function);
        for (const auto& object : module.objects) keep_alias_target(object);
        for (const auto& label : module.labels)
            if (label.is_global && label.definition)
                exports.insert(module.function(label.owner).link_symbol);
        for (const auto& object : data.objects) {
            if (object.address) reference_address(*object.address);
            for (const auto& relocation : object.relocations)
                reference_address(relocation.address);
        }
        for (const auto& function : managed.functions) {
            for (const auto& value : function.values) {
                if (value.callee) reference(module.function(*value.callee));
                if (value.label) reference_label(*value.label);
                if (value.object) reference_object(*value.object);
                if (value.rare->patch_sink) reference_object(value.rare->patch_sink->object);
                if (value.rare->patch_initial_address) reference_address(*value.rare->patch_initial_address);
            }
        }
        for (const auto id : raw.function_references)
            reference(module.function({id}));
        for (const auto id : raw.object_references)
            reference_object({id});
        for (const auto id : raw.object_definitions)
            reference_object({id});
    }
    for (const auto& group : groups) {
        auto& module = *group->hir;
        auto& lowered = *group->lowered;
        for (auto& function : module.functions) {
            if (function.linkage != Linkage::Global || !function.definition ||
                function.abi_explicit || function.naked ||
                hir::manual_interface(function) || function.definition->attribute("interrupt") ||
                exports.contains(function.link_symbol) ||
                whole_program_exported(function))
                continue;
            function.linkage = Linkage::Group;
            function.mergeable = false;
            if (!function.variadic && !function.address_taken && !function.returns_twice())
                function.abi_contract = hir::AbiContract::Dynamic;
        }
        for (auto& storage : lowered.data.objects) {
            auto& object = module.objects[storage.source.value];
            if (object.linkage != Linkage::Global || !object.definition ||
                exports.contains(object.link_symbol) ||
                whole_program_exported(object))
                continue;
            if (!storage.used && !storage.retain) object.linkage = Linkage::Group;
        }
    }
}

int run_cc(int argc, char** argv, Diagnostics& diagnostics, CompilerOptions& options) {
    if (!parse_cc_options(argc, argv, options, diagnostics)) return 1;
    if (options.show_help) { print_cc_help(); return 0; }
    if (options.show_version) { print_version(); return 0; }
    for (const auto& [name, arguments] : options.group_arguments) {
        if (std::ranges::find(options.input_groups, name) == options.input_groups.end()) {
            diagnostics.command_error("group '" + name + "' has options but no input");
            return 1;
        }
        auto own = std::make_shared<CompilerOptions>(options);
        if (!parse_group_options(name, arguments, *own, diagnostics) || !configure_models(*own, diagnostics)) return 1;
        options.group_options.emplace(name, std::move(own));
    }
    if (!configure_models(options, diagnostics)) return 1;
    const auto policy = warning_policy(options);
    diagnostics.set_warning_policy(policy);
    if (options.print_targets) { print_targets(); return 0; }
    if (!options.print_model_entries.empty()) {
        const auto* target = target_for_triple(options.target);
        if (!target) return 1;
        for (const auto& query : options.print_model_entries) {
            if (!model_registry().print_entry(std::cout, query, *target, options.target, diagnostics)) return 1;
        }
        return 0;
    }
    if (options.print_abis) { print_abis(options); return 0; }
    if (options.print_models) { print_models(); return 0; }
    if (options.print_profiles) { print_profiles(); return 0; }
    if (options.print_manglings) { print_manglings(); return 0; }
    if (options.print_optimizations) { print_optimizations(); return 0; }
    if (options.print_cpus) { print_cpus(options); return 0; }
    if (options.print_costs) return print_costs(options, diagnostics) ? 0 : 1;
    if (options.print_data_bases) { print_data_bases(); return 0; }
    if (options.print_init_tables) { print_init_tables(); return 0; }
    if (options.print_options) { print_options(options); return 0; }
    if (options.print_attributes) { print_attributes(); return 0; }
    if (options.print_registers) { print_registers(options); return 0; }
    if (options.print_keywords) { print_keywords(); return 0; }
    if (options.print_builtins) { print_builtins(options); return 0; }
    if (options.print_instructions) { print_instructions(options); return 0; }
    if (options.print_features) { print_features(options); return 0; }
    if (options.inputs.empty()) {
        diagnostics.command_error("no input files");
        return 1;
    }
    if (!target_for_triple(options.target)) {
        diagnostics.command_error(
            (options.target_explicit || options.profile_explicit ? "target '" : "default target '") +
            options.target + "' is not implemented; use --print-targets to list compiled-in targets");
        return 1;
    }
    // Without -E, -S, -c, or an output file, cc runs the inputs as a script:
    // it analyzes them and runs their $::eval items, emitting no code.
    const bool script = options.emit == EmitKind::Link;
    if (const auto& architecture = target_for_triple(options.target)->architecture;
        !target_backend_for(*target_for_triple(options.target)) &&
        options.emit != EmitKind::Preprocess && !script &&
        options.dependency_mode != DependencyMode::Only) {
        diagnostics.command_error(
            "code generation for " + std::string(architecture) +
            " is not implemented: for target '" + options.target +
            "', cc supports only -E, -M, scripts, and the --print-* queries");
        return 1;
    }
    if (options.debug_info && serializer(options.emit)) {
        diagnostics.command_error(
            "-g is not implemented for -emit-llvm and -emit-gimple output");
        return 1;
    }

    SourceManager sources;
    std::vector<std::string> preprocessed;
    std::vector<std::vector<std::filesystem::path>> dependencies;
    std::vector<const SourceFile*> preprocessed_sources;
    const bool compiling = options.emit != EmitKind::Preprocess &&
                           options.dependency_mode != DependencyMode::Only;
    const bool hold_outputs = compiling && policy.may_promote();
    diagnostics.defer_warning_errors(compiling);
    if (!preprocess_inputs(options, sources, diagnostics, preprocessed, dependencies,
                           preprocessed_sources, true)) return 1;
    const auto modules = module_outputs(options, diagnostics);
    if (diagnostics.errors() != 0) return 1;
    const auto write_dependencies = [&] {
        return emit_dependencies(options, sources, dependencies, true, diagnostics, modules);
    };
    if (!hold_outputs && !write_dependencies()) return 1;
    if (options.dependency_mode == DependencyMode::Only) return 0;
    if (options.emit == EmitKind::Preprocess) {
        std::ostringstream joined;
        for (const auto& source : preprocessed) joined << source;
        const auto output = options.output.value_or(default_output(options));
        std::string error;
        if (!write_output(output, joined.str(), error)) diagnostics.command_error(error);
        return diagnostics.errors() == 0 ? 0 : 1;
    }

    const auto* target = target_for_triple(options.target);
    auto subtarget = resolve_subtarget(*target, options, diagnostics);
    if (!subtarget) return 1;
    if (options.profile_sample_capture &&
        (subtarget->object_format() != ObjectFormat::Elf || serializer(options.emit) ||
         !target->supports_sample_capture)) {
        diagnostics.command_error("-fprofile-sample-capture requires native MIPS ELF output");
        return 1;
    }
    const GenericAbiCanonicalizer canonical_abi =
        [&](std::string_view name) -> std::optional<std::string> {
            const auto* abi = find_abi(*target,
                name.empty() ? std::string_view(options.abi) : name,
                options.target);
            return abi ? std::optional<std::string>(abi->canonical_name)
                       : std::nullopt;
        };
    const EvaluationLayoutInstaller install_expansion_evaluation = [&](Program& current) {
        install_early_evaluation_layout(current, options, target, *subtarget);
        current.evaluation_pointer_resolver = [&current, &options, &subtarget, &diagnostics](
            std::unique_ptr<Expr>& expression, const TypePtr& destination,
            const FunctionDecl* caller, std::span<const NameKey> locals) {
            return data::normalize_generic_pointer_async(current, expression, destination,
                caller, locals, options, *subtarget, diagnostics);
        };
    };

    // The groups, in the order of their first inputs. Each is a compilation
    // group of its own; their sections share one object.
    std::vector<std::unique_ptr<CompilationGroup>> groups;
    std::vector<std::string> unit_names;
    for (std::size_t input = 0; input < preprocessed_sources.size(); ++input) {
        const auto& name = options.input_groups[input];
        auto found = std::find_if(groups.begin(), groups.end(),
                                  [&](const auto& group) { return group->name == name; });
        if (found == groups.end()) {
            groups.push_back(std::make_unique<CompilationGroup>());
            groups.back()->name = name;
            found = std::prev(groups.end());
        }
        for (const auto* unit : split_source_units(sources, *preprocessed_sources[input])) {
            (*found)->units.push_back(unit);
            unit_names.push_back(unit->source_unit_at(1));
        }
    }
    std::uint32_t named_groups = 0;
    for (auto& group : groups) {
        group->options = options.for_group(group->name);
        group->options.group = group->name;
        if (options.print_call_interfaces)
            group->options.call_interfaces = std::make_shared<native::CallInterfaces>();
        if (group->name.empty()) continue;
        group->options.section_group = ++named_groups;
    }
    if (named_groups != 0 && !script && modules.empty() && subtarget->object_format() != ObjectFormat::Elf) {
        diagnostics.command_error("compilation groups in one output require an ELF target");
        return 1;
    }
    if (const auto reason = native::uncached_job(options, *subtarget, named_groups != 0);
        !reason.empty() && !script && !serializer(options.emit))
        native::note_uncached(options, diagnostics, reason);
    // When warnings can fail the command, stage stdout alongside named output
    // until the last warning check. Still validate every write during evaluation.
    std::string pending_stdout;
    std::unordered_map<std::string, std::string> written;
    const auto write_named = [&](std::string_view name, std::string_view bytes, std::string& error) {
        if (name == "-") {
            if (!hold_outputs) return write_output("-", bytes, error);
            pending_stdout += bytes;
            return true;
        }
        if (modules.contains(name)) {
            error = "output '" + std::string(name) + "' is a compiler module";
            return false;
        }
        if (std::none_of(options.named_outputs.begin(), options.named_outputs.end(),
                         [&](const auto& output) { return output.first == name; })) {
            const bool identifier = !name.empty() && !std::isdigit(static_cast<unsigned char>(name.front())) &&
                std::ranges::all_of(name, [](unsigned char ch) { return std::isalnum(ch) || ch == '_'; });
            error = "output '" + std::string(name) + "' is not declared; " +
                (identifier ? "declare it with -o " + std::string(name) + "=FILE"
                            : "name it with an identifier NAME and declare that with -o NAME=FILE");
            return false;
        }
        written[std::string(name)] += bytes;
        return true;
    };
    const auto write_named_outputs = [&] {
        if (diagnostics.errors() != 0) return;
        for (const auto& [name, file] : options.named_outputs) {
            if (modules.contains(name)) continue;
            std::string error;
            if (!write_file(file, written[name], error)) diagnostics.command_error(error);
        }
    };

    // Parses, expands, and lays out one group, through its static assertions.
    FunctionTargets function_targets;
    const auto analyze = [&](CompilationGroup& group) {
        auto& program = group.program;
        const auto& group_options = group.options;
        program.canonical_callable_abi = canonical_abi;
        program.abi_named_type = [&](std::string_view abi_name, std::string_view type_name)
            -> std::optional<BuiltinType> {
            const auto* abi = find_abi(*target, abi_name, options.target);
            if (!abi) return std::nullopt;
            for (const auto& [name, kind] : abi->named_types)
                if (name == type_name) return kind;
            return std::nullopt;
        };
        program.evaluation_write = write_named;
        program.evaluation_sources = &sources;
        program.address_bits = subtarget->abi_info().address_bits;
        if (options.constructor_table) program.constructor_abi = options.constructor_table->abi;
        if (options.destructor_table) program.destructor_abi = options.destructor_table->abi;
        program.evaluation_limits = {
            options.eval_byte_limit, options.eval_memory_limit,
            options.eval_step_limit, options.eval_depth_limit,
            options.generic_instance_limit, options.generic_depth_limit,
            options.eval_opportunistic_step_limit};
        program.evaluation_layout = {
            target->data_layout.byte_order == ByteOrder::Big
                ? EvaluationByteOrder::Big : EvaluationByteOrder::Little,
            subtarget->abi_info().natural_alignment_limit != 0
                ? subtarget->abi_info().natural_alignment_limit
                : target->data_layout.natural_alignment_limit,
            target->data_layout.f80_storage_bytes,
            target->data_layout.f80_alignment,
            target->data_layout.code_addresses,
            options.wrapv,
            options.floating_environment,
            subtarget->nan_encoding(),
            options.position_independent && !options.pie && options.semantic_interposition};
        // Macro execution precedes source declarations. Scalar layout queries
        // nevertheless use the same target-owned context as later required folds.
        std::optional macro_layout(hir::build_constant_context(program, group_options, *target, diagnostics));
        const LayoutQuery macro_size = [&macro_layout, target](const TypePtr& type) {
            return hir::layout_size(*macro_layout, macro_layout->intern_type(type), *target);
        };
        const LayoutQuery macro_align = [&macro_layout, target](const TypePtr& type) {
            return hir::layout_alignment(*macro_layout, macro_layout->intern_type(type), *target);
        };
        // Units order emission by their command-line positions in every group.
        program.source_units = unit_names;
        const auto group_definitions = std::make_shared<GroupTypeDefinitions>();
        const auto read_unit = [&](const SourceFile& source, Diagnostics& messages) {
            auto tokens = Lexer(source, messages).lex();
            if (!validate_embeds(source, messages) || messages.errors() != 0)
                tokens.clear();
            return tokens;
        };
        enum class Expansion { None, Calls, Syntax };
        const auto needs_expansion = [](const std::vector<Token>& tokens) {
            auto result = Expansion::None;
            bool in_attributes = false;
            for (std::size_t at = 0; at < tokens.size(); ++at) {
                if (tokens[at].is("[[")) in_attributes = true;
                if (tokens[at].is("]]")) in_attributes = false;
                const bool invocation = at + 2 < tokens.size() &&
                    tokens[at].kind == TokenKind::Identifier &&
                    !is_reserved_identifier(tokens[at].text) && tokens[at + 1].is("!") &&
                    (tokens[at + 2].is("(") || tokens[at + 2].is("[") || tokens[at + 2].is("{"));
                // A role attribute list begins with "[["; starting the head scan
                // at every token would be quadratic in a long statement.
                if (tokens[at].is("syntax") || invocation ||
                    (tokens[at].is("[[") && expansion_function_head(tokens, at)))
                    return Expansion::Syntax;
                if (in_attributes && tokens[at].is("expand") && at > 0 &&
                    (tokens[at - 1].is("[[") || tokens[at - 1].is(",")) &&
                    at + 1 < tokens.size() && tokens[at + 1].is("("))
                    result = Expansion::Calls;
            }
            return result;
        };
        const auto parse_unit = [&](const SourceFile& source, std::vector<Token> tokens,
                                    Diagnostics& messages, std::shared_ptr<GroupTypeDefinitions> definitions,
                                    Expansion expand) {
            std::shared_ptr<SyntaxExecution> execution;
            if (expand != Expansion::None) {
                execution = std::make_shared<SyntaxExecution>(sources, messages,
                    program.address_bits, macro_size, macro_align,
                    program.evaluation_limits, program.evaluation_layout,
                    install_expansion_evaluation, options.mangling, canonical_abi,
                    expand == Expansion::Syntax);
            }
            Parser parser(std::move(tokens), messages, std::move(execution), program.address_bits);
            parser.share_group_definitions(std::move(definitions), source.source_unit_at(1));
            return parser.parse();
        };
        const auto append = [&](Program unit) {
            for (auto& record : unit.records)
                if (!record.repeated) program.records.push_back(std::move(record));
            for (auto& enumeration : unit.enumerations)
                program.enumerations.push_back(std::move(enumeration));
            for (auto& assertion : unit.static_assertions)
                program.static_assertions.push_back(std::move(assertion));
            for (auto& item : unit.eval_items) program.eval_items.push_back(std::move(item));
            for (auto& type : unit.required_types) program.required_types.push_back(std::move(type));
            for (auto& label : unit.global_labels) program.global_labels.push_back(std::move(label));
            for (auto& function : unit.functions) program.functions.push_back(std::move(function));
            for (auto& object : unit.objects) program.objects.push_back(std::move(object));
        };
        const auto parse_serial = [&](const SourceFile& source) {
            auto tokens = read_unit(source, diagnostics);
            if (tokens.empty()) return false;
            const auto expand = needs_expansion(tokens);
            append(parse_unit(source, std::move(tokens), diagnostics, group_definitions, expand));
            return true;
        };
        const auto workers = worker_count(group.units.size(), group_options.jobs);
        if (workers < 2) {
            for (const auto* source : group.units)
                if (!parse_serial(*source)) return false;
        } else {
            // Seed the group's declarations with its first unit. Batches
            // share the definitions already published, including header tags.
            if (!parse_serial(*group.units.front())) return false;
            struct PendingUnit {
                DiagnosticBuffer messages;
                std::vector<Token> tokens;
                std::shared_ptr<GroupTypeDefinitions> definitions;
                std::optional<Program> unit;
                Expansion expand{};
            };
            for (std::size_t first = 1; first < group.units.size();) {
                const auto count = std::min(2 * workers, group.units.size() - first);
                std::vector<PendingUnit> pending(count);
                run_jobs(count, group_options.jobs, [&](std::size_t offset) {
                    auto& result = pending[offset];
                    const auto& source = *group.units[first + offset];
                    Diagnostics messages(diagnostics, result.messages);
                    messages.defer_warning_errors(true);
                    result.tokens = read_unit(source, messages);
                    if (result.tokens.empty()) return;
                    result.expand = needs_expansion(result.tokens);
                    if (result.expand != Expansion::None) return;
                    result.definitions = std::make_shared<GroupTypeDefinitions>();
                    result.definitions->prior = group_definitions.get();
                    result.unit.emplace(parse_unit(source, std::move(result.tokens), messages,
                                                   result.definitions, result.expand));
                });
                for (std::size_t offset = 0; offset < count; ++offset) {
                    auto& result = pending[offset];
                    const auto& source = *group.units[first + offset];
                    if (diagnostics.errors() != 0 || (result.unit &&
                        !result.definitions->publish(*group_definitions, *result.unit))) {
                        result = {};
                        if (!parse_serial(source)) return false;
                        continue;
                    }
                    result.messages.replay(diagnostics);
                    if (result.unit) append(std::move(*result.unit));
                    else if (!result.tokens.empty())
                        append(parse_unit(source, std::move(result.tokens), diagnostics,
                                          group_definitions, result.expand));
                    else return false;
                }
                first += count;
            }
        }
        if (diagnostics.errors() != 0) return false;
        // The checkers that $::format names are Cross source built into cc. While
        // -Wformat, which controls them, is on, a declaration that names one adds
        // that source as one more unit.
        if (diagnostics.enabled(Warning::Format) &&
            std::any_of(program.functions.begin(), program.functions.end(), [](const auto& function) {
                return std::any_of(function->attributes.begin(), function->attributes.end(),
                    [](const Attribute& attribute) {
                        return attribute.name == "check" && attribute.arguments.size() == 1 &&
                            attribute.arguments.front().starts_with("$::format::");
                    });
            })) {
            const std::string text = "namespace implementation {\n" + shipped_checker_source() + "}\n";
            const auto* library = sources.add("shipped:format.x", text);
            auto tokens = Lexer(*library, diagnostics).lex();
            auto identity = std::make_shared<FreshIdentifier>();
            identity->expansion = sources.next_expansion();
            identity->prefix = std::string(tokens[1].text);
            identity->source_unit = library->source_unit_at(1);
            auto origin = token_origin(tokens[1].location);
            origin.fresh = identity;
            // A private namespace uses the same identity as a source gensym.
            library = sources.add("shipped:format.x", text, {},
                {{tokens[1].location.offset, tokens[1].location.offset + tokens[1].text.size(), origin}});
            tokens = Lexer(*library, diagnostics).lex();
            program.checker_library_namespace = std::move(identity);
            Parser parser(std::move(tokens), diagnostics,
                          std::make_shared<SyntaxExecution>(sources, diagnostics,
                              program.address_bits, macro_size, macro_align,
                              program.evaluation_limits, program.evaluation_layout,
                              install_expansion_evaluation, options.mangling, canonical_abi),
                          program.address_bits);
            program.checker_library_unit = library->source_unit_at(1);
            parser.share_group_definitions(group_definitions, program.checker_library_unit);
            auto unit = parser.parse();
            for (auto& record : unit.records) program.records.push_back(std::move(record));
            for (auto& enumeration : unit.enumerations) program.enumerations.push_back(std::move(enumeration));
            for (auto& function : unit.functions) program.functions.push_back(std::move(function));
            for (auto& object : unit.objects) program.objects.push_back(std::move(object));
            program.source_units.push_back(program.checker_library_unit);
            if (diagnostics.errors() != 0) return false;
        }
        macro_layout.reset();
        if (!hir::validate_source_target_types(
                program, group_options, *target, diagnostics)) return false;
        if (options.verbose) std::cerr << "cc: expanding generics and compile-time evaluation\n";
        group.constant_addresses.diagnostics = &diagnostics;
        group.pointer_resolver =
            [&](std::unique_ptr<Expr>& expression, const TypePtr& destination,
                const FunctionDecl* caller, std::span<const NameKey> locals) {
                return data::normalize_generic_pointer_async(program, expression, destination,
                    caller, locals, group_options, *subtarget, diagnostics, &group.constant_addresses);
            };
        program.evaluation_pointer_resolver = [&](std::unique_ptr<Expr>& expression,
            const TypePtr& destination, const FunctionDecl* caller, std::span<const NameKey> locals) -> ContinuationTask<bool> {
            // An automatic attempt may defer to runtime without speculative diagnostics.
            std::ostringstream output;
            Diagnostics quiet(output);
            co_return co_await data::normalize_generic_pointer_async(program, expression, destination,
                caller, locals, group_options, *subtarget, quiet, &group.constant_addresses);
        };
        install_early_evaluation_layout(program, group_options, target, *subtarget);
        group.install_layout = [&](Program& current) {
            auto layout = std::make_shared<hir::Module>(
                hir::build_record_layout_context(current, group_options, *target, diagnostics));
            if (diagnostics.errors() != 0) return;
            auto completed = std::make_shared<CompletedEvaluationLayoutView>();
            install_evaluation_layout_queries(current, target, *subtarget, [&, layout, completed](
                TypePtr type, EvaluationLayoutKind kind = EvaluationLayoutKind::Complete) -> ContinuationTask<std::shared_ptr<hir::Module>> {
                const auto prepare = current.evaluation_prepare_layout;
                if (prepare && !(co_await prepare.async(type, kind))) co_return nullptr;
                // Published records use the settled view. A separate completed
                // demand-driven view is reusable only in its exact private scope.
                if (hir::layout_view_covers(*layout, current, type)) co_return layout;
                if (const auto cached = completed->find(current, type)) co_return cached;
                std::ostringstream output;
                Diagnostics quiet(output);
                auto seed = completed->seed(current);
                const bool extended = seed.has_value();
                auto required = std::make_shared<hir::Module>(co_await hir::build_required_layout_context_async(
                    current, group_options, *target, quiet, type, kind, std::move(seed).value_or(hir::Module{}), completed->proofs));
                if (quiet.errors()) co_return nullptr;
                completed->retain(current, type, required, extended);
                co_return required;
            });
        };
        // Check templates too, before instantiation can discard them.
        const auto processor = [&](const Attribute& attribute) -> const Subtarget* {
            const auto at = [&](std::size_t i) {
                return i < attribute.argument_locations.size() ? attribute.argument_locations[i] : attribute.location;
            };
            std::vector<std::string> names;
            for (const auto& spelling : attribute.arguments) {
                const auto name = decode_string_literal(spelling);
                if (!name || name->empty()) break;
                names.push_back(*name);
            }
            if (names.empty() || names.size() != attribute.arguments.size()) {
                diagnostics.error(at(names.size()), "target requires nonempty feature strings");
                return nullptr;
            }
            std::string error;
            std::size_t index = 0;
            const Subtarget* result = nullptr;
            if (!diagnostics.probe([&] {
                    result = function_targets.resolve(*subtarget, group_options, names, diagnostics, index);
                    return result != nullptr;
                }, &error))
                diagnostics.error(at(index), error);
            return result;
        };
        for (const auto& source : program.functions) {
            const auto* attribute = source->attribute("target");
            if (!attribute) continue;
            const auto* selected = processor(*attribute);
            if (!selected) return false;
            for (const auto* previous : program.functions_named(source->name)) {
                if (previous == source.get() || !same_function_entity(*source, *previous)) continue;
                const auto* other = previous->attribute("target");
                if (!other || processor(*other) != selected) {
                    if (!diagnostics.errors()) {
                        diagnostics.error(attribute->location, "conflicting target attributes for '" + source->name + "'");
                        diagnostics.note(previous->name_location, "other declaration is here");
                    }
                    return false;
                }
            }
        }
        if (!expand_semantics(program, diagnostics, options.evaluate_calls,
                              options.mangling, options.abi, group.pointer_resolver,
                              canonical_abi, group.install_layout, group_options.jobs)) return false;
        group.constant_addresses = {};
        if (options.verbose) std::cerr << "cc: building HIR\n";
        group.hir = hir::build(program, group_options, *target, diagnostics);
        if (diagnostics.errors()) return false;
        for (auto& function : group.hir->functions) {
            if (function.declarations.empty()) continue;
            const auto* declaration = function.definition ? function.definition : function.declarations.front();
            if (const auto* attribute = declaration->attribute("target")) {
                const auto* selected = processor(*attribute);
                if (!selected || selected == &*subtarget) continue;
                function.target_override = selected;
                const auto* abi = find_abi(*target, function.abi);
                if (!abi) continue;
                const auto layout = native::interfaces::classify_function(*group.hir, function, *subtarget, *abi);
                if (!layout) continue;
                for (const auto& reg : target->registers) {
                    if (!subtarget->supports_registry_feature(reg.feature) ||
                        selected->supports_registry_feature(reg.feature) ||
                        !layout_uses_register(*layout, reg.name)) continue;
                    diagnostics.error(attribute->location, "target of '" + function.source_name +
                        "' disables ABI register '" + std::string(reg.name) + "'");
                    return false;
                }
            }
        }
        if (diagnostics.errors() != 0) return false;
        // The enumerators of every unit's headers have their values, and only
        // `$::eval` items still name those that repeat another unit's.
        for (auto& enumeration : program.enumerations) {
            if (enumeration.repeated && program.eval_items.empty()) {
                enumeration.enumerators = std::vector<EnumDecl::Enumerator>();
                continue;
            }
            for (auto& enumerator : enumeration.enumerators)
                if (enumerator.value) enumerator.initializer.reset();
        }
        program.enumerator_index = {};
        group.size_of = [&group, target](const TypePtr& type) {
            return hir::layout_size(*group.hir, group.hir->intern_type(type), *target);
        };
        group.align_of = [&group, target](const TypePtr& type) {
            return hir::layout_alignment(*group.hir, group.hir->intern_type(type), *target);
        };
        if (!finalize_target_constants(program, diagnostics, group.size_of, group.align_of))
            return false;
        if (!group_options.debug_info && program.eval_items.empty()) {
            // No later evaluation or debug scopes need the source lookup
            // tables, typedefs or enumerators. Drop them before the next
            // group builds HIR.
            program.enumerator_index = {};
            program.function_index = {};
            program.object_index = {};
            program.record_index = {};
            program.enumerations = std::vector<EnumDecl>();
            program.static_assertions = std::vector<StaticAssertDecl>();
            program.required_types = std::vector<TypeRequirement>();
            for (auto& declaration : program.functions) {
                if (declaration->body) continue;
                const auto* function = group.hir->function(*declaration);
                // Naked contracts compare every endpoint. Data and raw
                // lowering consult the definition or the last prototype.
                if (!function || function->naked ||
                    (!function->definition && function->declarations.back() == declaration.get()))
                    continue;
                declaration->parameters = std::vector<ParameterDecl>();
                declaration->return_type.reset();
            }
        }
        return true;
    };

    std::shared_ptr<const sample::Profile> sample_profile;
    if (!options.profile_sample_use.empty()) {
        auto profile = sample::read(options.profile_sample_use, diagnostics);
        if (!profile) return 1;
        sample_profile = std::make_shared<const sample::Profile>(std::move(*profile));
    }
    // Frees the syntax of bodies that are not lowered to managed MIR, and
    // returns what frees each other one once it is lowered. Debugging
    // information describes the scopes in it, and a label its statement.
    const auto release_bodies = [](CompilationGroup& group) -> mir::BodyRelease {
        if (group.options.debug_info) return {};
        std::unordered_set<const FunctionDecl*> managed;
        for (const auto& function : group.hir->functions)
            if (function.ownership == hir::BodyOwnership::ManagedAst) managed.insert(function.definition);
        auto bodies = std::make_shared<std::unordered_map<const FunctionDecl*, Statement*>>();
        auto& program = group.program;
        for (auto* functions : {&program.functions, &program.evaluation_definitions, &program.expansion_definitions})
            for (auto& function : *functions) {
                // Data, raw lowering and the checks on naked declarations
                // have consumed the prototypes. HIR owns the resolved
                // signature. Keep the declaration for attributes and locations.
                if (!function->body) {
                    function->parameters = std::vector<ParameterDecl>();
                    function->return_type.reset();
                    function->required_types = std::vector<TypeRequirement>();
                    function->translation_context.reset();
                }
                if (!managed.contains(function.get())) function->body.reset();
                else if (function->body) bodies->emplace(function.get(), function->body.get());
            }
        return [bodies](const hir::Function& function) {
            if (!function.labels.empty()) return;
            // The body's end stays, for sample profiles.
            if (const auto body = bodies->find(function.definition); body != bodies->end())
                body->second->statements.clear();
        };
    };
    const auto lower = [&](CompilationGroup& group) {
        auto& hir_module = *group.hir;
        const auto& group_options = group.options;
        const auto* backend = target_backend_for(*target);
        if (options.verbose) {
            std::cerr << "cc: validating target HIR and ABI contracts\n";
        }
        const hir::AbiEndpoints abi_endpoints = [&](const hir::Function& function) {
            return backend->abi_endpoint_registers(hir_module, *subtarget, function);
        };
        hir::check_naked_declarations(hir_module, *subtarget, abi_endpoints, diagnostics);
        for (const auto& function : hir_module.functions) {
            if (function.ownership == hir::BodyOwnership::Discarded) continue;
            const auto check_vector = [&](hir::TypeId type, SourceLocation location) {
                if (hir_module.type(type).scalable)
                    diagnostics.error(location,
                        "scalable-vector values are not supported by the selected target backend");
            };
            check_vector(function.result_type, function.location);
            for (const auto& parameter : function.parameters)
                check_vector(parameter.type, parameter.location);
        }
        // Continue into body lowering after target-HIR diagnostics so independent
        // function-body errors can be reported in the same invocation.
        (void)backend->validate_hir(
            hir_module, *subtarget, group_options, diagnostics);
        if (options.verbose) std::cerr << "cc: lowering static data IR\n";
        auto data_module = data::lower(hir_module, *subtarget, diagnostics);
        backend->resolve_table_entries(data_module, hir_module, *subtarget);
        data::place_data_bases(hir_module, data_module, group_options);
        if (options.verbose) std::cerr << "cc: lowering raw MIR\n";
        auto raw_mir = backend->lower_raw(
            hir_module, *subtarget, diagnostics);
        for (const auto id : raw_mir.function_references) {
            hir_module.functions.at(id).used = true;
            // Raw jumps supply the registered interface, even to a private body.
            hir::stabilize_function_address(hir_module, {id});
        }
        if (options.verbose) std::cerr << "cc: lowering managed SSA MIR\n";
        auto managed_mir = mir::lower_managed(
            hir_module, *subtarget, group_options, diagnostics, abi_endpoints, release_bodies(group));
        if (target->instruction_model) {
            for (auto& body : managed_mir.functions) {
                const auto& entity = hir_module.function(body.source);
                if (entity.naked)
                    body.naked_stack_bytes = native::verify_naked(body, hir_module, *target,
                        mir::naked_endpoints(entity, abi_endpoints(entity)), diagnostics);
            }
        }
        if (diagnostics.errors() != 0) return false;
        if (!number_patch_sites(hir_module, managed_mir, raw_mir, unit_names.size(), named_groups,
                                group_options.section_group, diagnostics)) return false;
        if (group_options.profile_sample_capture || (sample_profile && !sample_profile->probes.empty()))
            mir::assign_sample_probes(managed_mir, hir_module, *subtarget, group_options);
        managed_mir.function_targets = &function_targets;
        managed_mir.sample_profile = sample_profile;
        mir::match_stale_probes(managed_mir);
        mir::validate_sample_probes(managed_mir, diagnostics, group_options.verbose);
        group.lowered.emplace(LoweredGroup{std::move(data_module), std::move(raw_mir),
                                           std::move(managed_mir)});
        if (options.whole_program || group_options.debug_info) release_unused_memory();
        return true;
    };
    // The last step that needs a group's syntax trees, but for the scopes of
    // function bodies that debugging information describes and the errors
    // about functions that were not lowered.
    const auto settle = [&](CompilationGroup& group) {
        mir::prepare_sample_lines(group.lowered->managed, *group.hir, group.options, diagnostics);
        if (group.options.ipa_reference_addressable) {
            auto& lowered = *group.lowered;
            mir::find_managed_objects(lowered.managed, *group.hir, lowered.raw, lowered.data);
            if (group.options.tree_ccp)
                mir::find_invariant_objects(lowered.managed, *group.hir, lowered.raw, lowered.data);
        }
        auto& program = group.program;
        for (auto& object : program.objects) object->initializer.reset();
        if (group.options.debug_info) return;
        std::unordered_set<const FunctionDecl*> kept;
        for (const auto& function : group.hir->functions)
            if (function.ownership == hir::BodyOwnership::ManagedAst) kept.insert(function.definition);
        for (auto* functions : {&program.functions, &program.evaluation_definitions, &program.expansion_definitions})
            for (auto& function : *functions)
                if (!kept.contains(function.get())) function->body.reset();
        // Include the bodies containing labels and static initializers.
        release_unused_memory();
    };
    // Optimize and emit one group's code and data.
    struct InlineBody {
        std::string name;
        std::uint64_t estimate;
        std::uint64_t optimized;
        std::size_t first_extent;
        std::size_t end_extent;
    };
    std::vector<InlineBody> inline_bodies;
    std::vector<assembler::SymbolExtent> extents;
    // Lengths depend on the assembler's final instruction sizes. Ask for
    // them even with -S when a model needs an exact division or a bound.
    const bool measure_rows = options.unwind_records &&
        std::ranges::any_of(options.unwind_records->fields, [](const auto& field) {
            return field.fact == UnwindFact::Length && (field.scale != 1 || field.width < 8);
        });
    std::vector<assembler::LabelIntervals> intervals;
    std::vector<SourceLocation> interval_locations;
    const auto defines_label = [&](const mir::FunctionAssembly& body, std::string_view name) {
        const auto label = assembly_symbol(subtarget->object_format(), name) + ":\n";
        return body.text.starts_with(label) || body.text.find('\n' + label) != std::string::npos;
    };
    const auto append_extent = [&](const hir::Function& entity, const mir::FunctionAssembly& body,
                                   std::vector<assembler::SymbolExtent>& sizes) {
        // A secondary entry into another function has no bytes of its own.
        if (body.text.empty()) return;
        const auto& name = entity.link_symbol;
        const auto format = subtarget->object_format();
        if (format == ObjectFormat::Elf) {
            sizes.push_back({name, {}});
            // An unrelated function is allowed to use this link name. Look
            // for the partition's definition in its owner's assembly.
            const auto cold = name + ".cold";
            if (defines_label(body, cold))
                sizes.push_back({cold, {}});
        } else {
            sizes.push_back({format == ObjectFormat::MachO ? "_" + name : name,
                assembly_local_prefix(format) + "cross.inline.end." + hir::label_stem(entity)});
        }
    };
    struct GroupAssembly {
        std::string header;
        std::string body;
        std::vector<std::string> sections;
        std::string stack_usage;
        std::vector<SourceNameRecord> source_names;
        std::vector<std::pair<std::string, SourceLocation>> row_prefixes;
        bool constant_store_packs{};
    };
    const auto generate_unpriced = [&](CompilationGroup& group, const Program& program, GroupAssembly& output,
                                       Diagnostics& messages, std::vector<assembler::SymbolExtent>& sizes,
                                       std::vector<InlineBody>& bodies, mir::InlineBudgetUsage* usage,
                                       mir::FitCache* fit_cache) {
        auto& hir_module = *group.hir;
        const auto& group_options = group.options;
        const auto* backend = target_backend_for(*target);
        if (group_options.jobs != 1)
            hir_module.alias_cache_mutex = std::make_shared<std::recursive_mutex>();
        hir_module.index_names();
        auto [data_module, raw_mir, managed_mir] = std::move(*group.lowered);
        group.lowered.reset();
        managed_mir.fit_cache = fit_cache;
        for (auto& function : managed_mir.functions)
            function.interface_registers = backend->interface_registers();
        if (group_options.call_interfaces)
            group_options.call_interfaces->record_addresses(managed_mir, data_module, hir_module);
        const bool native_output = group_options.emit == EmitKind::Assembly ||
            group_options.emit == EmitKind::Object || group_options.emit == EmitKind::Link;
        const auto costs = backend->dispatch_costs(*subtarget, group_options, hir_module.address_bits);
        mir::NativeTables tables{data_module, costs};
        const auto identities = native_output ? mir::observable_functions(
            managed_mir, hir_module, data_module, raw_mir, group_options) : std::vector<bool>{};
        mir::optimize(
            managed_mir, hir_module, *subtarget, group_options, messages,
            &data_module, [&](const hir::Function& callee) {
                return backend->call_transport(hir_module, *subtarget, group_options, callee);
            }, usage, native_output ? &tables : nullptr);
        if (native_output) {
            mir::lower_linear_recurrences(managed_mir, hir_module, tables, *subtarget, group_options);
            mir::clear_known_bits(managed_mir, hir_module, *subtarget, group_options);
        }
        mir::share_immutable_aggregates(managed_mir, hir_module, data_module,
                                        *subtarget, group_options);
        if (!mir::verify(managed_mir, hir_module, messages, group_options.jobs)) return false;
        // Line tables and sample profiles tell blocks on one line apart by
        // the discriminators of the optimized MIR.
        if ((group_options.debug_info && group_options.debug_info->lines) || sample_profile)
            mir::assign_discriminators(managed_mir, group_options.jobs);
        if (native_output)
            mir::merge_functions(managed_mir, hir_module, identities, *subtarget, group_options);
        if (group_options.verbose) {
            for (const auto& [leader, names] : managed_mir.merged_functions)
                for (const auto id : names)
                    std::cerr << "cc: merged " << hir_module.function(id).link_symbol << " into "
                              << hir_module.function({leader}).link_symbol << '\n';
            std::cerr << "cc: validating target ABI plans and managed legality\n";
        }
        {
            auto observation = fit_cache
                ? mir::FitCache::Observation(*fit_cache, "abi", managed_mir, hir_module)
                : mir::FitCache::Observation{};
            if (!backend->prepare_managed(
                    managed_mir, hir_module, *subtarget, group_options, messages)) return false;
        }
        if (subtarget->target().round_overaligned_locals)
            mir::round_overaligned_slots(managed_mir, hir_module, *subtarget);
        mir::discard_unreferenced_functions(managed_mir, hir_module, data_module);
        // A discarded initializer may have named the only references to
        // functions, and a discarded function to objects.
        while (options.ipa_reference_addressable &&
               mir::discard_write_only_objects(managed_mir, hir_module,
                                               data_module, raw_mir, group_options)) {
            mir::discard_unreferenced_functions(managed_mir, hir_module,
                                                data_module);
        }
        if (!mir::check_patch_owners(managed_mir, hir_module, messages)) return false;
        discard_unused_compound_literals(hir_module, data_module, managed_mir, raw_mir);
        if (group_options.verbose) std::cerr << "cc: emitting raw machine assembly\n";
        native::DebugFiles debug_files(group_options, unit_names.size() > 1, groups.size() > 1);
        native::DebugInfo debug(group_options, hir_module, managed_mir,
                                program, *subtarget, debug_files);
        auto raw_assembly = backend->emit_raw_assembly_with_debug(
            raw_mir, managed_mir, hir_module, *subtarget, group_options, debug,
            messages);
        if (messages.errors() != 0) return false;
        const codegen::ModuleView patch_data_module{
            hir_module, data_module, managed_mir, raw_mir, raw_assembly};
        raw_assembly.module_assembly += native::emit_patch_data_assembly(
            patch_data_module, *subtarget, group_options, messages);
        if (messages.errors() != 0) return false;
        const codegen::ModuleView codegen_module{
            hir_module, data_module, managed_mir, raw_mir, raw_assembly};
        if (!codegen::verify(codegen_module, messages)) return false;
        if (!codegen_module.fully_lowered()) {
            diagnose_codegen_ownership_gaps(hir_module, messages);
            return false;
        }

        if (group_options.emit == EmitKind::LlvmTextDebug) {
#if CROSS_ENABLE_LLVM_TEXT
            if (group_options.verbose) {
                std::cerr << "cc: serializing debug/compatibility LLVM IR\n";
            }
            debug::LlvmTextSerializer serializer(group_options, messages);
            output.body = serializer.serialize(codegen_module);
#else
            messages.command_error(
                "LLVM text serialization is unavailable in this build; "
                "configure with -DCROSS_ENABLE_LLVM_TEXT=ON");
#endif
            return messages.errors() == 0;
        }
        if (group_options.emit == EmitKind::GimpleTextDebug ||
            group_options.emit == EmitKind::GimpleRtlTextDebug) {
#if CROSS_ENABLE_GCC_GIMPLE_TEXT
            if (group_options.verbose) {
                std::cerr << "cc: serializing GCC GIMPLE backend-validation input\n";
            }
            const auto start = group_options.emit == EmitKind::GimpleRtlTextDebug
                ? debug::GimpleStart::Rtl
                : debug::GimpleStart::Gimple;
            debug::GimpleTextSerializer serializer(group_options, messages, start);
            output.body = serializer.serialize(codegen_module);
#else
            messages.command_error(
                "GCC GIMPLE serialization is unavailable in this build; "
                "configure with -DCROSS_ENABLE_GCC_GIMPLE_TEXT=ON");
#endif
            return messages.errors() == 0;
        }
        if (group_options.verbose) {
            std::cerr << "cc: selecting native " << backend->architecture()
                      << " Machine IR and emitting target assembly\n";
        }
        auto managed = backend->emit_managed_assembly(
            managed_mir, hir_module, *subtarget, group_options, debug, messages);
        auto functions = std::move(managed.functions);
        functions.insert(functions.end(), raw_assembly.functions.begin(),
                         raw_assembly.functions.end());
        native::share_endings(functions, hir_module, group_options, subtarget->object_format(), debug);
        for (auto& body : functions)
            if (const auto* cpu = hir_module.function(body.function).target_override)
                backend->function_directives(body.text, *cpu);
        if (group_options.print_inlining) {
            std::unordered_map<std::uint32_t, std::pair<std::uint64_t, std::uint64_t>> estimates;
            for (const auto& f : managed_mir.functions)
                estimates.emplace(f.source.value, std::pair{f.estimated_inline_bytes,
                    mir::estimated_body_bytes(f, hir_module, f.processor(*subtarget), group_options)});
            for (const auto& f : raw_mir.functions) {
                std::uint64_t estimate = 0;
                for (const auto& block : f.blocks)
                    estimate += block.instructions.size() * target->cost_model.inline_instruction_bytes;
                estimates.emplace(f.source.value, std::pair{estimate, estimate});
            }
            for (const auto& f : functions) {
                const auto& name = hir_module.function(f.function).link_symbol;
                const auto [estimate, optimized] = estimates.at(f.function.value);
                const auto first = sizes.size();
                append_extent(hir_module.function(f.function), f, sizes);
                bodies.push_back({name, estimate, optimized, first, sizes.size()});
            }
        } else if (group_options.measure_inline_sizes) {
            for (const auto& f : functions) append_extent(hir_module.function(f.function), f, sizes);
        }
        output.constant_store_packs = managed_mir.has_constant_store_packs;
        if (!debug.active()) managed_mir = {};
        raw_mir = {};
        if (measure_rows) {
            for (const auto& body : functions) {
                const auto& entity = hir_module.function(body.function);
                if (entity.naked) continue;
                const auto stem = native::unwind_label_prefix(subtarget->object_format(), entity);
                output.row_prefixes.emplace_back(stem, entity.location);
                if (defines_label(body, entity.link_symbol + ".cold"))
                    output.row_prefixes.emplace_back(stem + ".cold", entity.location);
            }
        }
        if (group_options.stack_usage && messages.errors() == 0)
            output.stack_usage = native::stack_usage_report(hir_module, group_options, functions);
        if (subtarget->object_format() == ObjectFormat::Elf &&
            resolved_bool(group_options, "f.emit-source-names")) {
            const auto record = [&](std::string_view link, std::string_view source, bool comdat = false) {
                if (!source.empty() && link != source)
                    output.source_names.push_back({std::string(link), std::string(source), comdat});
            };
            const auto source_spelling = [](const auto& entity) -> std::string_view {
                return entity.linker_source_name.empty() ? entity.source_name : entity.linker_source_name;
            };
            for (const auto& body : functions) {
                const auto& function = hir_module.function(body.function);
                const auto* original = &function;
                while (original->clone_of) original = &hir_module.function(*original->clone_of);
                std::string source(source_spelling(*original));
                if (!source.empty() && source != original->link_symbol) {
                    source += function.link_symbol.substr(original->link_symbol.size());
                    record(function.link_symbol, source, function.mergeable);
                    const auto cold = function.link_symbol + ".cold";
                    if (defines_label(body, cold)) record(cold, source + ".cold");
                }
                for (const auto id : function.labels) {
                    const auto& label = hir_module.labels[id.value];
                    const auto& label_source = label.linker_source_name.empty() ? label.qualified_name
                                                                              : label.linker_source_name;
                    if (label.is_global && label.link_symbol != label_source &&
                        defines_label(body, label.link_symbol))
                        record(label.link_symbol, label_source, function.mergeable);
                }
            }
            for (const auto& function : hir_module.functions) {
                if (!function.alias_target) continue;
                const auto source = source_spelling(function);
                if (function.link_symbol == source) continue;
                const bool comdat = std::ranges::any_of(hir_module.functions, [&](const auto& candidate) {
                    return candidate.mergeable && candidate.link_symbol == *function.alias_target;
                });
                record(function.link_symbol, source, comdat);
            }
            for (const auto& object : data_module.objects) {
                const auto& entity = hir_module.object(object.source);
                if (!entity.literal && (object.initializer != data::InitializerKind::Declaration || entity.alias_target))
                    record(entity.link_symbol, source_spelling(entity));
            }
        }
        auto text = native::emit_module_assembly(codegen_module, std::move(functions),
                                                 *subtarget, group_options, messages);
        output.body = debug.finish(std::move(text));
        if (group_options.section_group)
            output.sections = group_sections(output.body, group_options.section_group);
        output.header = std::move(managed.header) + debug_files.directives();
        return messages.errors() == 0;
    };

    // Observe the unit after allocation, literal interning and assembly.
    // An instruction-only estimate cannot know which scalar constants
    // disappear, which packs share a literal, or how much padding is emitted.
    const auto generate = [&](CompilationGroup& group, const Program& program, GroupAssembly& output,
                              Diagnostics& messages, std::vector<assembler::SymbolExtent>& sizes,
                              std::vector<InlineBody>& bodies, mir::InlineBudgetUsage* usage = nullptr,
                              mir::FitCache* fit_cache = nullptr) {
        auto& opt = group.options;
        const bool size = opt.optimize_for == OptimizationGoal::Size ||
                          opt.optimize_for == OptimizationGoal::MinimumSize;
        const bool native = opt.emit == EmitKind::Assembly || opt.emit == EmitKind::Object ||
                            opt.emit == EmitKind::Link;
        const auto emit = [&] {
            return generate_unpriced(group, program, output, messages, sizes, bodies, usage, fit_cache);
        };
        if (!size || !native || !opt.tree_slp_vectorize || !target->cost_model.constant_store_pack_saving ||
            !target->integrated_assembler || group.lowered->managed.functions.empty()) return emit();

        struct Observation {
            CompilationGroup group;
            GroupAssembly assembly;
            DiagnosticBuffer diagnostics;
            std::ostringstream listing;
            std::vector<assembler::SymbolExtent> sizes;
            std::vector<InlineBody> bodies;
            mir::InlineBudgetUsage usage;
            bool valid{};
        };
        const auto observe = [&](Observation& observation, bool pack) {
            auto& trial = observation.group;
            trial.hir = group.hir;
            trial.lowered = group.lowered;
            trial.lowered->managed.allow_constant_store_packs = pack;
            trial.options = opt;
            if (opt.call_interfaces)
                trial.options.call_interfaces = std::make_shared<native::CallInterfaces>(*opt.call_interfaces);
            trial.options.verbose = false;
            trial.options.print_machine_after.clear();
            if (opt.listing) trial.options.listing = &observation.listing;
            if (usage) observation.usage = *usage;
            Diagnostics pending(messages, observation.diagnostics);
            try {
                observation.valid = generate_unpriced(trial, program, observation.assembly, pending,
                    observation.sizes, observation.bodies, usage ? &observation.usage : nullptr, fit_cache);
            } catch (const FatalDiagnostic&) {
                // The transformation is optional. A diagnostic from the
                // chosen lowering is emitted when that lowering is published.
            }
        };
        const auto bytes = [&](const Observation& observation) -> std::optional<assembler::CodeAndReadOnlySize> {
            std::string text = observation.assembly.header;
            text += group_preamble(observation.assembly.sections, opt.section_group);
            text += observation.assembly.body;
            SourceManager probe_sources;
            target_backend_for(*target)->format_directives(text, *subtarget);
            const auto* listing = probe_sources.add("<store-pack-size>", std::move(text));
            assembler::CodeAndReadOnlySize result;
            assembler::Options as;
            as.compiler_output = true;
            as.code_and_read_only_size = &result;
            std::ostringstream discarded;
            Diagnostics quiet(discarded);
            if (!target->integrated_assembler({listing}, *subtarget, as, probe_sources, quiet)) return {};
            return result;
        };
        Observation packed, scalar;
        observe(packed, true);
        bool keep = packed.valid && !packed.assembly.constant_store_packs;
        if (!keep) {
            observe(scalar, false);
            const auto packed_size = packed.valid ? bytes(packed) : std::nullopt;
            const auto scalar_size = scalar.valid && packed_size ? bytes(scalar) : std::nullopt;
            keep = packed_size && scalar_size && packed_size->bytes < scalar_size->bytes &&
                packed_size->bytes + packed_size->section_padding <
                scalar_size->bytes + scalar_size->section_padding;
        }
        auto& chosen = keep ? packed : scalar;
        if (!chosen.valid || opt.verbose || !opt.print_machine_after.empty()) {
            group.lowered->managed.allow_constant_store_packs = keep;
            return emit();
        }
        group.hir = std::move(chosen.group.hir);
        group.lowered.reset();
        opt.call_interfaces = std::move(chosen.group.options.call_interfaces);
        output = std::move(chosen.assembly);
        chosen.diagnostics.replay(messages);
        if (opt.listing) *opt.listing << chosen.listing.str();
        if (usage) *usage = chosen.usage;
        for (auto& body : chosen.bodies) {
            body.first_extent += sizes.size();
            body.end_extent += sizes.size();
            bodies.push_back(std::move(body));
        }
        sizes.insert(sizes.end(), std::make_move_iterator(chosen.sizes.begin()),
                     std::make_move_iterator(chosen.sizes.end()));
        return messages.errors() == 0;
    };

    // Size observations run on independent copies of the group's lowering.
    // Only publish the diagnostics and optional listings of the chosen result.
    const auto emit_group = [&](CompilationGroup& group, GroupAssembly& output) {
        auto& opt = group.options;
        const auto emit = [&] {
            return generate(group, group.program, output, diagnostics, extents, inline_bodies);
        };
        if (opt.inline_group_allowance) {
            opt.inline_group_growth = opt.inline_group_allowance;
            return emit();
        }
        if (!opt.inline_group_growth || !*opt.inline_group_growth || !opt.inline_functions)
            return emit();
        const auto seed = opt.inline_group_seed;
        if (!target->integrated_assembler) {
            if (!seed) return emit();
            diagnostics.command_error("-finline-group-seed requires an integrated assembler");
            return false;
        }
        std::optional<mir::FitCache> fit_cache(std::in_place, opt, *subtarget,
            group.lowered->managed, group.lowered->data, group.lowered->managed.sample_profile);
        std::optional<native::FitFunctionCache> native_cache(std::in_place);
        const auto release_trials = [&] {
            native_cache.reset();
            fit_cache.reset();
        };
        const auto emit_unmeasured = [&] {
            release_trials();
            return emit();
        };
        // A full trial also records the listings the chosen one publishes.
        struct Observation {
            GroupAssembly assembly;
            DiagnosticBuffer messages;
            std::string listing;
            std::vector<assembler::SymbolExtent> sizes;
            std::vector<InlineBody> bodies;
            mir::InlineBudgetUsage usage;
            std::uint64_t bytes{};
        };
        const auto trial_options = [&](std::uint64_t budget, bool listed = false) {
            auto settings = opt;
            settings.inline_group_growth = budget;
            settings.emit = EmitKind::Assembly;
            settings.measure_inline_sizes = true;
            if (resolved_text(opt, "f.incremental-cache").empty())
                settings.fit_function_cache = &*native_cache;
            settings.print_inlining = listed && opt.print_inlining;
            settings.verbose = false;
            settings.print_machine_after.clear();
            settings.call_interfaces = listed && opt.call_interfaces
                ? std::make_shared<native::CallInterfaces>() : nullptr;
            return settings;
        };
        const auto assembled_bytes = [&](std::string text, std::span<assembler::SymbolExtent> sizes)
            -> std::optional<std::uint64_t> {
            SourceManager listings;
            target_backend_for(*target)->format_directives(text, *subtarget);
            const auto* listing = listings.add("<inline-size>", std::move(text));
            assembler::Options as;
            as.compiler_output = true;
            as.symbol_extents = sizes;
            std::ostringstream discarded;
            Diagnostics quiet(discarded);
            if (!target->integrated_assembler({listing}, *subtarget, as, listings, quiet))
                return std::nullopt;
            std::uint64_t bytes = 0;
            for (const auto& symbol : sizes) bytes += symbol.bytes;
            return bytes;
        };
        const auto measure = [&](std::uint64_t budget, bool last = false) -> std::optional<Observation> {
            Observation result;
            {
                CompilationGroup trial;
                trial.hir = group.hir;
                trial.lowered = group.lowered;
                trial.options = trial_options(budget, true);
                std::ostringstream listing;
                trial.options.listing = &listing;
                Diagnostics pending(diagnostics, result.messages);
                fit_cache->trial(budget, false, last);
                if (last) native_cache->close();
                if (!generate(trial, group.program, result.assembly, pending, result.sizes,
                              result.bodies, &result.usage, &*fit_cache))
                    return std::nullopt;
                result.listing = std::move(listing).str();
            }
            std::string text = result.assembly.header;
            text += group_preamble(result.assembly.sections, opt.section_group);
            text += result.assembly.body;
            const auto bytes = assembled_bytes(std::move(text), result.sizes);
            if (!bytes) return std::nullopt;
            result.bytes = *bytes;
            return result;
        };
        const auto requested = *opt.inline_group_growth;
        const auto goal = requested - requested / 32;
        const auto project = [](long double next, std::uint64_t minimum, std::uint64_t upper) {
            const auto projected = next >= static_cast<long double>(upper)
                ? upper : static_cast<std::uint64_t>(next);
            return std::max(minimum, projected);
        };
        // Price a sparse change with paired native probes. Both sides omit
        // the same unchanged bodies and use fixed call interfaces. The
        // resulting delta is only a starting point for the full fit.
        const auto first_allowance = [&]() -> std::uint64_t {
            const auto& lowered = *group.lowered;
            if (lowered.managed.functions.size() < 128 || !opt.function_sections ||
                !lowered.managed.object_definitions.empty() ||
                subtarget->object_format() != ObjectFormat::Elf || opt.section_group)
                return requested;

            const auto* backend = target_backend_for(*target);
            auto positive = lowered.managed;
            auto positive_hir = *group.hir;
            auto positive_options = trial_options(requested);
            positive_options.inline_functions_called_once = false;
            DiagnosticBuffer buffer;
            Diagnostics quiet(diagnostics, buffer);
            const auto plan = [&](mir::ManagedModule& module, hir::Module& hir,
                                  const CompilerOptions& settings, mir::InlineBudgetUsage* usage) {
                for (auto& body : module.functions)
                    body.interface_registers = backend->interface_registers();
                module.fit_cache = &*fit_cache;
                mir::inline_calls(module, hir, *subtarget, settings, quiet, &lowered.data,
                    [&](const hir::Function& callee) {
                        return backend->call_transport(hir, *subtarget, settings, callee);
                    }, usage);
                mir::discard_unreferenced_functions(module, hir, lowered.data);
            };
            mir::InlineBudgetUsage usage;
            plan(positive, positive_hir, positive_options, &usage);
            // A small batch gives too little evidence to replace the first
            // full observation with a projection from partial code.
            if (quiet.errors() || usage.growing_sites < 64) return requested;
            auto zero = lowered.managed;
            auto zero_hir = *group.hir;
            auto zero_options = trial_options(0);
            zero_options.inline_functions_called_once = false;
            plan(zero, zero_hir, zero_options, nullptr);
            if (quiet.errors()) return requested;

            const auto body_count = group.hir->functions.size();
            std::vector<const mir::ManagedFunction*> floor(body_count);
            for (const auto& body : zero.functions) floor[body.source.value] = &body;
            std::vector<bool> changed(body_count);
            const auto same_site = [](const mir::InlineSite& a, const mir::InlineSite& b) {
                return a.callee == b.callee && a.parent == b.parent &&
                       a.location.file == b.location.file && a.location.offset == b.location.offset;
            };
            for (const auto& body : positive.functions) {
                const auto id = body.source.value;
                changed[id] = !floor[id] ||
                    !std::ranges::equal(body.inline_sites, floor[id]->inline_sites, same_site);
            }
            for (const auto& body : zero.functions)
                if (!positive.owns(body.source)) changed[body.source.value] = true;
            const auto changed_count = std::ranges::count(changed, true);
            if (changed_count == 0 ||
                static_cast<std::size_t>(changed_count) > lowered.managed.functions.size() / 4)
                return requested;

            const auto prune = [&](mir::ManagedModule& module, hir::Module& hir) {
                std::erase_if(module.functions, [&](const mir::ManagedFunction& body) {
                    if (changed[body.source.value]) return false;
                    module.definitions.erase(body.source.value);
                    hir.function(body.source).ownership = hir::BodyOwnership::Discarded;
                    return true;
                });
            };
            prune(positive, positive_hir);
            prune(zero, zero_hir);

            const auto probe = [&](mir::ManagedModule module, hir::Module hir,
                                   CompilerOptions& settings) -> std::optional<std::uint64_t> {
                if (module.functions.empty()) return 0;
                settings.ipa_ra = false;
                settings.ipa_vrp = false;
                settings.private_abi = false;
                settings.ipa_cp_clone = false;
                settings.debug_info.reset();
                if (settings.jobs != 1) hir.alias_cache_mutex = std::make_shared<std::recursive_mutex>();
                hir.index_names();
                fit_cache->trial(*settings.inline_group_growth, true);
                mir::optimize_after_inlining(module, hir, *subtarget, settings, quiet, &lowered.data);
                if (sample_profile) mir::assign_discriminators(module, settings.jobs);
                {
                    mir::FitCache::Observation observation(*fit_cache, "abi", module, hir);
                    if (quiet.errors() ||
                        !backend->prepare_managed(module, hir, *subtarget, settings, quiet))
                        return std::nullopt;
                }
                if (target->round_overaligned_locals)
                    mir::round_overaligned_slots(module, hir, *subtarget);
                native::DebugFiles files(settings, unit_names.size() > 1, false);
                native::DebugInfo debug(settings, hir, module, group.program, *subtarget, files);
                auto assembly = backend->emit_managed_assembly(
                    module, hir, *subtarget, settings, debug, quiet);
                if (quiet.errors()) return std::nullopt;
                std::vector<assembler::SymbolExtent> sizes;
                for (const auto& body : assembly.functions)
                    append_extent(hir.function(body.function), body, sizes);
                // Retain the data definitions, including private literals
                // referenced by the selected bodies. References to omitted
                // functions, including aliases, remain relocations.
                for (auto& entity : hir.functions) entity.alias_target.reset();
                const mir::AssemblyBundle raw_assembly;
                const codegen::ModuleView view{hir, lowered.data, module, lowered.raw, raw_assembly};
                assembly.header += native::emit_module_assembly(
                    view, std::move(assembly.functions), *subtarget, settings, quiet);
                if (quiet.errors()) return std::nullopt;
                return assembled_bytes(std::move(assembly.header), sizes);
            };
            const auto floor_bytes = probe(std::move(zero), std::move(zero_hir), zero_options);
            if (!floor_bytes) return requested;
            const auto positive_bytes = probe(std::move(positive), std::move(positive_hir),
                                              positive_options);
            if (!positive_bytes) return requested;
            const auto growth = *positive_bytes - std::min(*positive_bytes, *floor_bytes);
            if (growth <= requested &&
                (!usage.refused_sites || requested - growth <= requested / 16))
                return requested;
            // Leave room for growth outside the sampled bodies and for
            // the call interfaces suppressed in the probe.
            const auto probe_goal = goal - goal / 8;
            const auto scale = growth ? static_cast<long double>(probe_goal) / growth : 2;
            return project(requested * scale, 1, UINT64_MAX);
        };
        auto budget = seed ? *seed : first_allowance();
        unsigned attempt = 1;
        auto sample = budget ? measure(budget) : std::nullopt;
        if (!seed && !sample && budget != requested) {
            ++attempt;
            budget = requested;
            sample = measure(budget);
        }
        if (!seed && !sample) return emit_unmeasured();
        const auto publish = [&](Observation best) {
            release_trials();
            if (!opt.print_machine_after.empty() || opt.verbose || serializer(opt.emit)) {
                best = {};
                return emit();
            }
            group.lowered.reset();
            output = std::move(best.assembly);
            best.messages.replay(diagnostics);
            std::cerr << best.listing;
            if (opt.print_inlining) {
                // The output's assembly measures the published bodies again.
                const auto base = extents.size();
                for (const auto& extent : best.sizes) extents.push_back({extent.symbol, extent.end_label});
                for (auto body : best.bodies) {
                    body.first_extent += base;
                    body.end_extent += base;
                    inline_bodies.push_back(std::move(body));
                }
            }
            return !diagnostics.errors();
        };
        if (!seed && !sample->usage.growing_sites && budget == requested)
            return publish(std::move(*sample));
        // A seed almost always fits, and then nothing follows the floor.
        auto best = measure(0, seed.has_value());
        if (!best) {
            if (seed) {
                diagnostics.command_error("cannot measure zero allowance for -finline-group-seed");
                return false;
            }
            if (budget == requested) return publish(std::move(*sample));
            sample.reset();
            return emit_unmeasured();
        }
        const auto floor = best->bytes;
        std::uint64_t lo = 0, lo_growth = 0;
        std::optional<std::uint64_t> hi;
        std::uint64_t hi_growth = 0;
        // A clone or a loop can make size nonmonotone. Keep a measured fit
        // even if the next observation overshoots or cannot be assembled.
        for (; sample; ++attempt) {
            const auto growth = sample->bytes - std::min(sample->bytes, floor);
            if (growth <= requested) {
                lo = budget;
                lo_growth = growth;
                best = std::move(sample);
                if (seed && budget == *seed) break;
                // Use a batch of observed growth decisions before extrapolating
                // their price. A sparse group keeps the conservative charge.
                if (best->usage.growing_sites < 32 || !best->usage.refused_sites ||
                    requested - growth <= requested / 16) break;
            } else {
                hi = budget;
                hi_growth = growth;
            }
            if (attempt == 5 || (hi && *hi - lo <= 1) || lo == UINT64_MAX) break;
            const long double next = hi
                ? lo + static_cast<long double>(*hi - lo) * (goal - lo_growth) / (hi_growth - lo_growth)
                : static_cast<long double>(budget) * (growth ? static_cast<long double>(goal) / growth : 2);
            const auto upper = hi ? *hi - 1 : UINT64_MAX;
            budget = project(next, lo + 1, upper);
            sample.reset();
            sample = measure(budget);
        }
        opt.inline_group_growth = lo;
        if (opt.print_inlining)
            std::cerr << "inline-budget\t" << requested << '\t' << lo << '\t'
                      << floor << '\t' << lo_growth << '\n';
        sample.reset();
        return publish(std::move(*best));
    };

    for (auto& group : groups)
        if (!analyze(*group)) return 1;
    if (groups.size() > 1) {
        // Groups with an output of their own keep the names they would have alone.
        if (modules.empty()) {
            std::vector<hir::Module*> joined;
            for (auto& group : groups) joined.push_back(&*group->hir);
            hir::number_repeated_local_names(joined, options);
        }
        if (!check_group_symbols(groups, diagnostics)) return 1;
    }
    // $::eval items run in command-line order of their units, then in
    // source order.
    std::unordered_map<std::string_view, std::size_t> positions;
    for (const auto& name : unit_names) positions.emplace(name, positions.size());
    struct Item { std::size_t position; CompilationGroup* group; std::size_t index; };
    std::vector<Item> items;
    for (auto& group : groups) {
        for (std::size_t index = 0; index < group->program.eval_items.size(); ++index) {
            const auto location = group->program.eval_items[index].location;
            const auto found = location.file
                ? positions.find(location.file->source_unit_at(location.line)) : positions.end();
            items.push_back({found == positions.end() ? positions.size() : found->second,
                             group.get(), index});
        }
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const Item& left, const Item& right) { return left.position < right.position; });
    for (const auto& item : items) {
        // The declarations are final now, so the items share one view of
        // the addresses, unless one of them completed a record of its own.
        auto& group = *item.group;
        auto& revision = group.program.constant_address_layout_revision;
        if (!revision) {
            group.constant_addresses.module.reset();
            revision = 0;
        }
        if (!run_eval_item(group.program, item.index, diagnostics, group.size_of, group.align_of)) return 1;
    }
    for (auto& group : groups) group->program.constant_address_layout_revision.reset();
    const auto finish_warning_checks = [&] {
        diagnostics.defer_warning_errors(false);
        if (diagnostics.failed()) return false;
        if (hold_outputs && !write_dependencies()) return false;
        std::string error;
        if (!pending_stdout.empty() && !write_output("-", pending_stdout, error)) {
            diagnostics.command_error(error);
            return false;
        }
        return true;
    };
    if (script) {
        if (!finish_warning_checks()) return 1;
        write_named_outputs();
        return diagnostics.errors() == 0 ? 0 : 1;
    }

    std::string header;
    std::string assembly;
    std::string stack_usage;
    std::vector<SourceNameRecord> source_names;
    if (options.whole_program) {
        std::unordered_set<std::string> exports;
        if (!read_whole_program_exports(options, exports, diagnostics)) return 1;
        for (auto& group : groups)
            if (!lower(*group)) return 1;
        if (diagnostics.failed()) return 1;
        internalize_whole_program(groups, exports);
        for (auto& group : groups) settle(*group);
    }
    std::vector<std::string> module_text;
    for (std::size_t index = 0; index < groups.size(); ++index) {
        if (!options.whole_program && !lower(*groups[index])) return 1;
        if (diagnostics.failed()) continue;
        if (!options.whole_program) settle(*groups[index]);
        GroupAssembly output;
        if (!emit_group(*groups[index], output)) return 1;
        groups[index]->hir.reset();
        groups[index]->program = {};
        release_unused_memory();
        stack_usage += output.stack_usage;
        for (auto& [stem, location] : output.row_prefixes) {
            intervals.push_back({std::move(stem), {}});
            interval_locations.push_back(location);
        }
        if (serializer(options.emit)) {
            module_text.push_back(std::move(output.body));
            continue;
        }
        // Every group's module directives are the same; they precede all code.
        if (index == 0) header = std::move(output.header);
        assembly += group_preamble(output.sections, groups[index]->options.section_group);
        groups[index]->sections = output.sections.size();
        assembly += output.body;
        source_names.insert(source_names.end(), std::make_move_iterator(output.source_names.begin()),
                            std::make_move_iterator(output.source_names.end()));
    }
    if (!finish_warning_checks()) return 1;
    const auto output = options.output.value_or(default_output(options));
    if (serializer(options.emit)) {
        for (std::size_t i = 0; i < groups.size(); ++i) {
            const auto& path = modules.empty() ? output : modules.at(groups[i]->name);
            std::string error;
            if (!write_output(path, module_text[i], error)) diagnostics.command_error(error);
        }
        write_named_outputs();
        return diagnostics.errors() == 0 ? 0 : 1;
    }
    if (named_groups != 0) assembly += group_table(groups, subtarget->abi_info().address_bits / 8);
    assembly = std::move(header) + std::move(assembly);
    if (options.stack_usage) {
        std::string error;
        if (!write_file(output_file(options).replace_extension(".su"), stack_usage, error))
            diagnostics.command_error(error);
    }
    if (subtarget->object_format() == ObjectFormat::MachO) {
        assembly += ".subsections_via_symbols\n";
    } else if (options.mark_cross_object && subtarget->object_format() == ObjectFormat::Elf) {
        assembly += ".section ";
        assembly += assembler::elf::cross_compiled_section;
        assembly += ",\"e\",@progbits\n";
    }
    assembly += source_name_table(source_names, subtarget->abi_info().address_bits / 8);
    target_backend_for(*target)->format_directives(assembly, *subtarget);
    if (diagnostics.errors() != 0) return 1;
    if (options.emit == EmitKind::Assembly && intervals.empty()) {
        std::string error;
        if (!write_output(output, assembly, error)) {
            diagnostics.command_error(error);
        }
        if (!options.print_inlining || diagnostics.errors()) {
            write_named_outputs();
            return diagnostics.errors() == 0 ? 0 : 1;
        }
    }
    if (target->integrated_assembler) {
        // The target's own assembler reads the assembly in process;
        // -save-temps keeps it beside the object.
        auto listing = output;
        listing.replace_extension(".s");
        if (options.emit == EmitKind::Object && options.save_temps && listing != output) {
            std::string error;
            if (!write_file(listing, assembly, error)) diagnostics.command_error(error);
        }
        if (options.verbose) {
            std::cerr << "cc: assembling " << target_backend_for(*target)->architecture()
                      << " assembly in process\n";
        }
        const auto* source = sources.add(listing, std::move(assembly));
        assembler::Options assembler_options;
        assembler_options.compiler_output = true;
        assembler_options.symbol_extents = extents;
        assembler_options.intervals = intervals;
        const auto object = target->integrated_assembler(
            {source}, *subtarget, assembler_options, sources, diagnostics);
        for (std::size_t i = 0; i < intervals.size(); ++i) {
            for (const auto& field : options.unwind_records->fields) {
                if (field.fact != UnwindFact::Length) continue;
                const auto bits = field.width * 8 - unsigned(field.is_signed);
                for (const auto bytes : intervals[i].bytes) {
                    if (bytes % field.scale == 0 && (bits == 64 || (bytes / field.scale) >> bits == 0)) continue;
                    diagnostics.error(interval_locations[i], "unwind field '" + field.name +
                        (bytes % field.scale ? "' is not a multiple of scale" : "' does not fit its width after scale"));
                    return 1;
                }
            }
        }
        if (object && options.emit == EmitKind::Assembly && !intervals.empty()) {
            std::string error;
            if (!write_output(output, source->text, error)) diagnostics.command_error(error);
        }
        if (object) {
            for (const auto& body : inline_bodies) {
                std::uint64_t bytes = 0;
                for (auto i = body.first_extent; i < body.end_extent; ++i) bytes += extents[i].bytes;
                std::cerr << "inline-function\t" << body.name << '\t' << body.estimate << '\t' << bytes
                          << '\t' << body.optimized << '\n';
            }
        }
        if (object && options.emit == EmitKind::Object) {
            std::string error;
            if (!write_file(output,
                            std::string_view(reinterpret_cast<const char*>(object->data()),
                                             object->size()),
                            error)) {
                diagnostics.command_error(error);
            }
        }
    } else {
        diagnostics.command_error("target '" + options.target +
                                  "' has no in-process assembler for object output");
    }
    write_named_outputs();
    return diagnostics.errors() == 0 ? 0 : 1;
}

} // namespace

int cpp_main(int argc, char** argv) {
    Diagnostics diagnostics(std::cerr, "cpp");
    CompilerOptions options;
    int status;
    try {
        status = run_cpp(argc, argv, diagnostics, options);
    } catch (const FatalDiagnostic&) {
        status = 1;
    }
    report_warning_summary(options, diagnostics);
    return status;
}

int cc_main(int argc, char** argv) {
    Diagnostics diagnostics(std::cerr);
    CompilerOptions options;
    int status;
    try {
        status = run_cc(argc, argv, diagnostics, options);
    } catch (const FatalDiagnostic&) {
        status = 1;
    } catch (const mir::FitCacheVerificationFailure& failure) {
        diagnostics.command_error("MIR cache verification failed for function " +
                                  std::to_string(failure.function.value));
        return 1;
    } catch (const native::CacheVerificationFailure& failure) {
        diagnostics.command_error("incremental cache verification failed for " + failure.function);
        return 1;
    }
    report_warning_summary(options, diagnostics);
    return status;
}

} // namespace cross
