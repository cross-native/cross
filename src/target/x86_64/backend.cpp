// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/x86_64/backend.hpp"

#include "backend/native/call_interfaces.hpp"
#include "backend/native/function_cache.hpp"
#include "backend/native/function_jobs.hpp"
#include "backend/native/machine_pipeline.hpp"
#include "middle/data_ir.hpp"
#include "middle/machine_ir.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_slp.hpp"
#include "model/model.hpp"
#include "target/backend.hpp"
#include "target/subtarget.hpp"
#include "target/x86_64/dynamic_abi_plan.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/manual_abi_plan.hpp"
#include "target/x86_64/manual_endpoint.hpp"
#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/tail_calls.hpp"
#include "target/x86_64/raw_backend.hpp"

#include <ranges>

namespace cross::x86_64 {
namespace {

// Selection exposes implicit writes, PHI transfers, ABI copies and
// the clobbers of nested calls, including sibling transfers.
native::PrivateCallSummary written_registers(const machine::Function& function) {
    native::PrivateCallSummary summary;
    std::array<bool, 64> touched{};
    const auto note = [&](machine::Register reg) {
        const auto unit = reg.kind == machine::RegisterKind::Physical
            ? std::optional(machine::PhysicalRegisterId{reg.id}) : machine::storage_register(function, reg.id);
        if (unit && unit->value < touched.size()) touched[unit->value] = true;
    };
    const auto inspect = [&](const machine::Instruction& op) {
        // A marker only names the register that a value is in already.
        if (op.opcode != Opcode::IntrinsicNoop)
            for (const auto reg : op.defs) note(reg);
        for (const auto reg : op.clobbers) note(reg);
        for (const auto& reservation : op.register_reservations)
            if (reservation.unit.value < touched.size()) touched[reservation.unit.value] = true;
    };
    machine::for_each_instruction(function, inspect);
    if (function.frame.program) {
        for (const auto& op : function.frame.program->before_prologue) inspect(op);
        for (const auto& op : function.frame.program->after_prologue) inspect(op);
    }
    for (const auto saved : function.callee_saved_registers)
        if (saved.value < touched.size()) touched[saved.value] = false;
    for (unsigned unit = 0; unit < touched.size(); ++unit)
        if (touched[unit]) summary.clobbers.push_back({unit});
    return summary;
}

// `(u8)(byte + x)`, in the wider type that C computes in, only needs the
// low byte of each side. As a byte operation it reads the byte from memory
// and does not hold a register for it until then. The same goes for words.
bool narrow_memory_arithmetic(mir::ManagedFunction& function, hir::Module& module, const CompilerOptions& options) {
    using K = mir::ValueKind;
    using B = mir::BinaryOperation;
    using C = mir::CastOperation;
    if (!options.fold_memory_operands || !options.machine_combine) return false;
    const auto get = [&](mir::ValueId id) -> const mir::ManagedValue& { return function.values[id.value]; };
    const auto bits = [&](mir::ValueId id) { return hir::type_bits(module, get(id).type); };
    const auto cast = [&](const mir::ManagedValue& v, C kind) { return v.kind == K::Cast && v.cast == kind; };
    const auto truncated = [&](const mir::ManagedValue& v) {
        if (!cast(v, C::Truncate) || module.type(v.type).kind != hir::Type::Kind::Builtin ||
            module.type(v.type).builtin == BuiltinType::Bool) return false;
        const auto width = hir::type_bits(module, v.type);
        return width == 8 || width == 16;
    };
    if (std::ranges::none_of(function.values, truncated)) return false;
    std::vector<unsigned> uses(function.values.size());
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            for (const auto operand : get(id).operands) ++uses[operand.value];
            for (const auto& edge : get(id).incoming) ++uses[edge.value.value];
            for (const auto& argument : get(id).call_arguments) if (argument.value) ++uses[argument.value->value];
        }
        if (block.terminator.value) ++uses[block.terminator.value->value];
    }
    bool changed = false;
    for (auto& block : function.blocks) {
        std::vector<mir::ValueId> values;
        values.reserve(block.values.size());
        for (const auto id : block.values) {
            const auto narrowed = [&] {
                if (!truncated(get(id))) return false;
                auto source = get(id).operands[0];
                const auto width = bits(id);
                const auto mask = (std::uint64_t{1} << width) - 1;
                // A mask that keeps the whole byte.
                while (get(source).kind == K::Binary && get(source).binary == B::BitAnd && uses[source.value] == 1 &&
                       get(get(source).operands[1]).kind == K::ConstantInteger &&
                       (get(get(source).operands[1]).integer & mask) == mask) source = get(source).operands[0];
                const auto& wide = get(source);
                if (wide.kind != K::Binary || uses[source.value] != 1 || bits(source) > 64 ||
                    (wide.binary != B::Add && wide.binary != B::Subtract && wide.binary != B::BitAnd &&
                     wide.binary != B::BitOr && wide.binary != B::BitXor)) return false;
                for (unsigned side = wide.binary == B::Subtract ? 1 : 0; side < 2; ++side) {
                    const auto extended = wide.operands[side], other = wide.operands[1 - side];
                    if ((!cast(get(extended), C::ZeroExtend) && !cast(get(extended), C::SignExtend)) ||
                        uses[extended.value] != 1) continue;
                    const auto byte = get(extended).operands[0];
                    if (bits(byte) != width || uses[byte.value] != 1 || !mir::load_kind(get(byte).kind) ||
                        module.type(get(byte).type).builtin == BuiltinType::Bool ||
                        get(byte).is_volatile_access || get(other).kind == K::ConstantInteger) continue;
                    // Unsigned, since the sum of two signed bytes can overflow.
                    const auto type = *module.builtin(width == 8 ? BuiltinType::U8 : BuiltinType::U16);
                    const auto operation = wide.binary;
                    const auto append = [&](mir::ManagedValue v) {
                        v.type = type;
                        v.location = get(id).location;
                        v.inline_site = get(id).inline_site;
                        v.id = {static_cast<std::uint32_t>(function.values.size())};
                        function.values.push_back(std::move(v));
                        values.push_back(function.values.back().id);
                        return function.values.back().id;
                    };
                    const auto view = [&](mir::ValueId from, C kind) {
                        if (get(from).type == type) return from;
                        mir::ManagedValue v;
                        v.kind = K::Cast;
                        v.cast = kind;
                        v.operands = {from};
                        return append(std::move(v));
                    };
                    const auto low = view(other, C::Truncate), memory = view(byte, C::Reinterpret);
                    mir::ManagedValue sum;
                    sum.kind = K::Binary;
                    sum.binary = operation;
                    sum.operands = side ? std::vector{low, memory} : std::vector{memory, low};
                    const auto result = append(std::move(sum));
                    auto& narrow = function.values[id.value];
                    narrow.cast = C::Reinterpret;
                    narrow.operands = {result};
                    return true;
                }
                return false;
            }();
            changed |= narrowed;
            values.push_back(id);
        }
        block.values = std::move(values);
    }
    if (changed) mir::remove_dead_values(function, module, options.floating_environment);
    return changed;
}

void refine_contract(DynamicAbiPlan& plan, const hir::Function& entity, const native::PrivateCallSummary& summary) {
    // An argument that the body only reads still holds its value afterwards.
    auto used = fixed_contract_registers(plan, entity, false);
    for (auto reg : summary.clobbers) used.at(reg.value) = true;
    std::erase_if(plan.clobbers, [&](const auto& name) {
        const auto* view = find_register_view(name);
        if (!view || view->register_class != RegisterClass::integer || used[view->storage_id]) return false;
        plan.preserved_ranges[view->storage_id] = {0, 64};
        return true;
    });
}

// Only publish after every reader in a layer has finished. A cycle
// retains the original fixed-point contract on all its edges.
template<class Job>
void lower_jobs(const mir::ManagedModule& module, const hir::Module& hir, DynamicAbiPlans& plans,
                const CompilerOptions& options, Diagnostics& diagnostics, Job job) {
    const auto count = module.functions.size();
    const auto jobs = options.print_machine_after.empty() ? options.jobs : 1;
    if (!options.ipa_ra || plans.entries().empty()) {
        native::run_function_jobs(count, jobs, diagnostics, [&](auto i, Diagnostics& local) {
            job(i, local, false);
        });
        return;
    }
    native::DirectCalls calls(count);
    for (std::size_t i = 0; i < count; ++i) calls.define(module.functions[i].source.value, i);
    std::vector<DynamicAbiPlan*> contracts(count);
    for (auto& plan : plans.mutable_entries()) contracts[calls.indices.at(plan.function.value)] = &plan;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& body = module.functions[i];
        for (const auto& block : body.blocks) {
            for (auto id : block.values) {
                const auto& value = body.values[id.value];
                if (value.kind != mir::ValueKind::Call) continue;
                if (value.callee && plans.find(*value.callee)) calls.call(i, value.callee->value);
                else contracts[i] = nullptr;
            }
        }
    }
    const auto recursive = calls.recursive();
    std::vector<std::optional<native::PrivateCallSummary>> summaries(count);
    calls.callee_first().run(jobs, diagnostics, [&](auto i, Diagnostics& local) {
        summaries[i] = job(i, local, contracts[i] != nullptr);
    }, [&](auto layer) {
        (void)plans.mutable_entries();
        for (auto i : layer)
            if (contracts[i] && !recursive[i] && summaries[i])
                refine_contract(*contracts[i], hir.function(contracts[i]->function), *summaries[i]);
    });
}

void list_call_interfaces(const mir::ManagedModule& managed_module, const hir::Module& hir_module,
                          const ManualAbiPlans& manual_plans, const DynamicAbiPlans& dynamic_plans,
                          const Subtarget& subtarget, const CompilerOptions& options) {
    const auto& target = subtarget.target();
    for (const auto& body : managed_module.functions) {
        const auto& entity = hir_module.function(body.source);
        auto& entry = options.call_interfaces->functions[body.source.value];
        const auto* plan = dynamic_plans.find(body.source);
        if (!plan) {
            entry.fallback = manual_plans.find(body.source) ? "manual" : "target-unsupported";
            continue;
        }
        entry.private_layout = true;
        if (!options.ipa_ra) continue;
        const auto& abi = *model_registry().find_abi(entity.abi);
        const auto& fixed = dynamic_plans.abi_preserved_ranges(entity.abi);
        const auto& kept = dynamic_plans.preserved_ranges(hir_module, body.source);
        std::array<bool, 64> transport{};
        const auto mark = [&](const auto& pieces) {
            for (const auto& piece : pieces)
                if (piece.location.kind == LocationKind::Register)
                    transport[find_register_view(piece.location.reg)->storage_id] = true;
        };
        for (const auto& arg : plan->call.arguments) mark(arg.pieces);
        if (plan->result) mark(plan->result->pieces);
        std::array<const RegisterView*, 64> widest{};
        for (const auto& view : register_views()) {
            const auto id = view.storage_id;
            const PreservedRegisterRange range{view.bit_offset, unsigned(view.bit_offset) + view.bits};
            if (transport[id] || !kept[id].contains(range) || fixed[id].contains(range) ||
                !subtarget.supports_registry_feature(find_register(target, view.name)->feature) ||
                register_reserved(target, options, abi, view.name) ||
                (widest[id] && widest[id]->bits >= view.bits)) continue;
            widest[id] = &view;
        }
        for (const auto* view : widest)
            if (view) entry.kept.emplace_back(view->name);
    }
}

// Dynamic layouts can change when a different function changes the
// group-wide preservation plan. Capture the actual contract for each
// boundary the native job can query.
struct DynamicAbiKey {
    std::string bytes;

    template<class... T> void fields(const T&... values) { (put(values), ...); }
    template<class T> requires (std::is_integral_v<T> || std::is_enum_v<T>)
    void put(T value) {
        bytes += std::to_string(static_cast<std::uint64_t>(value));
        bytes += ':';
    }
    void put(std::string_view value) {
        put(value.size());
        bytes += value;
    }
    template<class T> void put(const std::vector<T>& values) {
        put(values.size());
        for (const auto& value : values) put(value);
    }
    template<class T> void put(const std::optional<T>& value) {
        put(value.has_value());
        if (value) put(*value);
    }
    void put(const ScalarMode& value) {
        const auto& [kind, bits] = value;
        fields(kind, bits);
    }
    void put(const AbiValue& value) {
        const auto& [mode, transport, alignment, count, bits, elements, offsets, is_union, flexible, order,
                     signed_] = value;
        fields(mode, transport, alignment, count, bits, elements, offsets, is_union, flexible, order, signed_);
    }
    void put(const Location& value) {
        const auto& [kind, reg, offset] = value;
        fields(kind, reg, offset);
    }
    void put(const ValuePiece& value) {
        const auto& [loc, offset, bits, carrier, indirect, extension, copies, promotion] = value;
        fields(loc, offset, bits, carrier, indirect, extension, copies, promotion);
    }
    void put(const ArgumentAssignment& value) {
        const auto& [index, mode, pieces, shadows, indirect, image_alignment, size, align] = value;
        fields(index, mode, pieces, shadows, indirect, image_alignment, size, align);
    }
    void put(const AbiCursorUsage& value) {
        const auto& [cursor, count] = value;
        fields(cursor, count);
    }
    void put(const AbiImplicitRegisterValue& value) {
        const auto& [reg, bits, width] = value;
        fields(reg, bits, width);
    }
    void put(const CallLayout& value) {
        const auto& [args, stack_base, spill, used, out, align, named, cursors, variadic, hidden] = value;
        fields(args, stack_base, spill, used, out, align, named, cursors, variadic, hidden);
    }
    void put(const ReturnAssignment& value) {
        const auto& [index, mode, carrier, pieces, indirect, reg, size, align, error] = value;
        fields(index, mode, carrier, pieces, indirect, reg, size, align, error);
    }
    void put(const DynamicAbiPlan* plan) {
        put(plan != nullptr);
        if (!plan) return;
        const auto& [id, call, result, clobbers, preserved, ranges] = *plan;
        fields(id.value, call, result, clobbers, preserved);
        for (const auto& [begin, end] : ranges) fields(begin, end);
    }
};

class Backend final : public TargetBackend {
public:
    native::JumpTableCosts dispatch_costs(const Subtarget& subtarget,
                                         const CompilerOptions& options, unsigned) const override {
        return jump_table_costs(subtarget, options);
    }

    std::string_view architecture() const override { return "x86-64"; }

    void function_directives(std::string& text, const Subtarget& cpu) const override {
        std::string enter, leave;
        for (const auto& feature : subtarget_table_for(cpu.target())->features) {
            const bool enabled = cpu.has_feature(feature.name);
            if (enabled == cpu.translation().has_feature(feature.name)) continue;
            const auto directive = [&](bool on) {
                return std::string(on ? ".arch ." : ".arch .no") + std::string(feature.name) + "\n";
            };
            enter += directive(enabled);
            leave.insert(0, directive(!enabled));
        }
        text.insert(0, enter);
        text += leave;
    }

    native::MachineNames machine_names() const override {
        return x86_64::machine_names();
    }

    bool is_implicit_machine_symbol(const machine::SymbolOperand& symbol,
                                    const Subtarget& subtarget) const override {
        using R = AddressRelocation;
        switch (static_cast<R>(symbol.relocation.value)) {
        case R::GotBaseRip:
        case R::GotBaseDelta:
            return subtarget.object_format() == ObjectFormat::Elf &&
                   symbol.name == "_GLOBAL_OFFSET_TABLE_";
        case R::TlsIndexRip:
        case R::TlsIndexAbsolute:
            return subtarget.object_format() == ObjectFormat::Coff &&
                   symbol.name == "_tls_index";
        default:
            return false;
        }
    }

    bool validate_hir(
        const hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options,
        Diagnostics& diagnostics) const override {
        if (resolved_bool(options, "m.red-zone") &&
            subtarget.object_format() == ObjectFormat::Coff) {
            diagnostics.command_error(
                "option '-mred-zone' is unavailable for the x86-64 COFF "
                "platform contract");
            return false;
        }
        if (options.code_model == CodeModel::Kernel &&
            options.position_independent) {
            diagnostics.command_error(
                "x86-64 '-mcmodel=kernel' is incompatible with -fpic/-fpie");
            return false;
        }
        for (const auto& object : hir_module.objects) {
            if (!object.is_thread_local) continue;
            if (object.tls_model == "local-dynamic" && (!object.definition || object.alias_target) &&
                object.visibility == hir::SymbolVisibility::Default) {
                diagnostics.error(object.location, "local-dynamic TLS needs a definition in this module or non-default visibility");
            }
            if (subtarget.object_format() != ObjectFormat::Elf &&
                (object.tls_model == "local-dynamic" || object.tls_model == "global-dynamic")) {
                diagnostics.error(object.location, "dynamic TLS models require ELF");
            }
            if (subtarget.object_format() == ObjectFormat::MachO) {
                diagnostics.error(
                    object.location,
                    "Darwin x86-64 TLS uses the TLV resolver ABI; standalone Cross does not insert that hidden call");
            } else if (subtarget.object_format() != ObjectFormat::Elf &&
                       subtarget.object_format() != ObjectFormat::Coff) {
                diagnostics.error(
                    object.location,
                    "the selected x86-64 object format has no registered call-free TLS access model");
            }
        }
        (void)build_manual_abi_plans(
            hir_module, subtarget.target(), subtarget, options,
            diagnostics);
        return diagnostics.errors() == 0;
    }

    void resolve_table_entries(data::Module& data, hir::Module& module,
                               const Subtarget& subtarget) const override {
        for (auto& object : data.objects) {
            if (!module.object(object.source).table_entry) continue;
            const auto use_direct_entry = [&](data::AddressConstant& address) {
                if (!address.function || address.addend != 0) return;
                const auto& adapter = module.function(*address.function);
                if (!adapter.definition || !adapter.definition->adapted_function) return;
                const auto underlying = module.function_ids.find(adapter.definition->adapted_function);
                if (underlying == module.function_ids.end()) return;
                const auto& target = module.function(underlying->second);
                if (!can_use_direct_table_entry(module, adapter, target, subtarget)) return;
                address.function = target.id;
                hir::stabilize_function_address(module, target.id);
            };
            if (object.address) use_direct_entry(*object.address);
            for (auto& relocation : object.relocations) use_direct_entry(relocation.address);
        }
    }

    static bool can_use_direct_table_entry(
        const hir::Module& module, const hir::Function& adapter,
        const hir::Function& target, const Subtarget& subtarget) {
        const auto& registry = model_registry();
        const auto& caller_abi = *registry.find_abi(adapter.abi);
        const auto& callee_abi = *registry.find_abi(target.abi);
        const auto caller = classify_signature(caller_abi, {}, {}, subtarget.enabled_features());
        const auto callee = classify_signature(callee_abi, {}, {}, subtarget.enabled_features());
        if (!caller || !callee ||
            caller_abi.return_address_bytes != callee_abi.return_address_bytes ||
            caller.layout.call.used_stack_size < callee.layout.call.used_stack_size ||
            caller.layout.call.outgoing_area_alignment < callee.layout.call.outgoing_area_alignment)
            return false;

        DynamicAbiPlans plans;
        plans.initialize_preservation();
        const auto& expected = plans.preserved_ranges(module, adapter.id);
        const auto& provided = plans.preserved_ranges(module, target.id);
        for (std::size_t reg = 0; reg < expected.size(); ++reg) {
            if (!provided[reg].contains(expected[reg])) return false;
        }
        return true;
    }

    mir::EndpointRegisters abi_endpoint_registers(const hir::Module& module, const Subtarget& subtarget,
                                                  const hir::Function& function) const override {
        return naked_interface(module, subtarget, function).registers;
    }

    mir::RawModule lower_raw(
        const hir::Module& hir_module, const Subtarget& subtarget,
        Diagnostics& diagnostics) const override {
        return x86_64::lower_raw(hir_module, subtarget, diagnostics, [&](const hir::Function& function) {
            return naked_interface(hir_module, subtarget, function, &diagnostics);
        });
    }

    std::optional<unsigned> call_transport(const hir::Module& module, const Subtarget& subtarget,
                                           const CompilerOptions&,
                                           const hir::Function& callee) const override {
        return x86_64::call_transport(module, callee, subtarget);
    }

    mir::AssemblyBundle emit_raw_assembly(
        const mir::RawModule& raw_module,
        const mir::ManagedModule& managed_module,
        const hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options,
        Diagnostics& diagnostics) const override {
        return x86_64::emit_raw_assembly(
            raw_module, managed_module, hir_module, subtarget, options,
            diagnostics);
    }

    mir::AssemblyBundle emit_raw_assembly_with_debug(
        const mir::RawModule& raw_module,
        const mir::ManagedModule& managed_module,
        const hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options, native::DebugInfo& debug,
        Diagnostics& diagnostics) const override {
        return x86_64::emit_raw_assembly(
            raw_module, managed_module, hir_module, subtarget, options,
            diagnostics, &debug);
    }

    bool prepare_managed(
        mir::ManagedModule& managed_module, hir::Module& hir_module,
        const Subtarget& subtarget, const CompilerOptions& options,
        Diagnostics& diagnostics) const override {
        const auto& target = subtarget.target();
        for (const auto& body : managed_module.functions)
            if (hir_module.function(body.source).naked)
                check_naked_transfers(body, hir_module, body.processor(subtarget), diagnostics);
        if (diagnostics.errors()) return false;
        const bool machine_code = options.emit != EmitKind::LlvmTextDebug &&
            options.emit != EmitKind::GimpleTextDebug && options.emit != EmitKind::GimpleRtlTextDebug;
        if (machine_code &&
            !native::settle_private_calls(managed_module, hir_module, subtarget, options, diagnostics))
            return false;
        auto manual_plans = build_manual_abi_plans(
            hir_module, target, subtarget, options, diagnostics,
            &managed_module);
        if (diagnostics.errors() != 0) return false;

        auto dynamic_plans = build_dynamic_abi_plans(
            managed_module, hir_module, manual_plans, subtarget, options, diagnostics);
        if (diagnostics.errors() != 0) return false;
        const auto original_count = managed_module.functions.size();
        if (mir::specialize_surviving_calls(
                managed_module, hir_module, subtarget, options)) {
            CompilerOptions cleanup_options = options;
            cleanup_options.inline_functions = false;
            cleanup_options.inline_unit_limit = 0;
            cleanup_options.ipa_cp_clone = false;
            // Only the appended bodies acquired new constants. Repeating
            // scalar simplification elsewhere can break up dispatch tables.
            managed_module.unsettled.assign(original_count, false);
            managed_module.unsettled.resize(managed_module.functions.size(), true);
            mir::optimize(
                managed_module, hir_module, subtarget, cleanup_options,
                diagnostics);
            managed_module.unsettled.clear();
            if (!mir::verify(
                    managed_module, hir_module, diagnostics)) {
                return false;
            }
            dynamic_plans = build_dynamic_abi_plans(
                managed_module, hir_module, manual_plans, subtarget, options,
                diagnostics);
        }
        // Calls and returns place records from and into memory themselves;
        // the debug serializers' compilers pass records their own way.
        bool boundaries = false;
        if (machine_code) {
            const auto reads = [&](const mir::ManagedValue& call, std::size_t index) {
                return reads_record_argument(hir_module, subtarget, call, index);
            };
            for (auto& function : managed_module.functions) {
                std::vector<mir::RecordRegisterPiece> returns;
                boundaries = lower_register_record_values(function, hir_module, dynamic_plans,
                                                            subtarget, options, diagnostics, returns) || boundaries;
                boundaries = mir::lower_record_boundaries(function, hir_module, target,
                                                          managed_module.record_effects.get(), reads) ||
                             boundaries;
                boundaries = lower_register_record_arguments(function, hir_module, subtarget,
                                                             options, diagnostics) || boundaries;
                boundaries = lower_record_parameter_storage(function, hir_module, subtarget,
                                                             options) || boundaries;
                boundaries = mir::pack_records(function, hir_module, subtarget, options, returns) || boundaries;
                boundaries = narrow_memory_arithmetic(function, hir_module, options) || boundaries;
            }
        }
        if (boundaries && !mir::verify(managed_module, hir_module, diagnostics)) return false;
        return diagnostics.errors() == 0;
    }

    machine::Module lower_machine(
        const mir::ManagedModule& managed_module,
        const hir::Module& hir_module,
        const Subtarget& subtarget, const CompilerOptions& options,
        Diagnostics& diagnostics) const override {
        const auto& target = subtarget.target();
        const auto manual_plans = build_manual_abi_plans(
            hir_module, target, subtarget, options, diagnostics,
            &managed_module);
        if (diagnostics.errors() != 0) return {};
        auto dynamic_plans = build_dynamic_abi_plans(
            managed_module, hir_module, manual_plans, subtarget, options, diagnostics);
        if (diagnostics.errors() != 0) return {};

        machine::Module result;
        if (options.ipa_ra && !dynamic_plans.entries().empty()) {
            result.functions.resize(managed_module.functions.size());
            lower_jobs(managed_module, hir_module, dynamic_plans, options, diagnostics,
                [&](std::size_t index, Diagnostics& local, bool summarize) -> std::optional<native::PrivateCallSummary> {
                    auto selected = lower_managed_machine(managed_module, hir_module, manual_plans, dynamic_plans,
                                                          subtarget, options, local, &managed_module.functions[index]);
                    if (selected.functions.empty()) return {};
                    auto& body = result.functions[index];
                    body = std::move(selected.functions.front());
                    if (summarize) return written_registers(body);
                    return {};
                });
        } else {
            result = lower_managed_machine(managed_module, hir_module, manual_plans, dynamic_plans,
                                           subtarget, options, diagnostics);
        }
        if (options.call_interfaces)
            list_call_interfaces(managed_module, hir_module, manual_plans, dynamic_plans, subtarget, options);
        return result;
    }

    std::optional<mir::ManagedAssembly> incremental_assembly(
        mir::ManagedModule& managed, hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options, native::DebugInfo&, Diagnostics& diagnostics) const override {
        std::optional<native::FunctionCache> cache;
        if (native::cacheable_functions(*this, managed, hir_module, subtarget, options, diagnostics)) {
            cache.emplace(hir_module, subtarget, options);
            if (!cache->active()) return {};
        } else if (!native::prints_functions_alone(managed, subtarget, options)) {
            return {};
        }
        DiagnosticBuffer messages;
        Diagnostics local(diagnostics, messages);
        const auto manual = build_manual_abi_plans(hir_module, subtarget.target(), subtarget, options, local, &managed);
        auto dynamic = build_dynamic_abi_plans(managed, hir_module, manual, subtarget, options, local);
        if (!messages.empty()) return {};

        const auto count = managed.functions.size();
        std::vector<std::optional<native::FunctionResult>> functions(count);
        std::vector<std::optional<machine::Function>> pooled(count);
        std::vector<unsigned char> hits(count);
        try {
            lower_jobs(managed, hir_module, dynamic, options, local,
                       [&](std::size_t index, Diagnostics& worker, bool summarize) -> std::optional<native::PrivateCallSummary> {
                const auto& body = managed.functions[index];
                const auto compile = [&](Diagnostics& fresh) -> std::optional<native::FunctionResult> {
                    auto module = lower_managed_machine(managed, hir_module, manual, dynamic,
                                                        subtarget, options, fresh, &body);
                    if (!native::prepare_machine_assembly(module, *this, hir_module, subtarget, options, fresh))
                        return {};
                    auto emitted = x86_64::emit_managed_machine_assembly(
                        module, hir_module, manual, dynamic, subtarget, options, fresh);
                    if (emitted.functions.size() != 1) return {};
                    auto assembly = std::move(emitted.functions.front());
                    std::optional<native::PrivateCallSummary> summary;
                    if (summarize) summary = written_registers(module.functions.front());
                    // Functions sharing literals must see earlier entries in unit order.
                    if (assembly.unit_literals) pooled[index] = std::move(module.functions.front());
                    return native::FunctionResult{std::move(assembly), std::move(summary), {}};
                };
                if (!cache) {
                    functions[index] = compile(worker);
                } else {
                    const native::FunctionInputs inputs{body, hir_module, subtarget, options, nullptr, false,
                        mir::sample_block_counts(managed, body, hir_module), {}};
                    auto key = cache->key(inputs);
                    DynamicAbiKey plans;
                    for (auto id : key.functions) plans.put(dynamic.find({id}));
                    key.append(plans.bytes);
                    functions[index] = cache->evaluate(key, hir_module.function(body.source), worker,
                                                       hits[index], compile);
                }
                return functions[index] ? functions[index]->summary : std::nullopt;
            });
        } catch (const native::UnmodeledCacheRead&) {
            return {};
        }
        // Replay diagnostics in phase order through the ordinary pipeline.
        if (!messages.empty() || std::ranges::any_of(functions, [](const auto& f) { return !f; })) return {};

        machine::Module shared;
        std::vector<std::size_t> indices;
        for (std::size_t index = 0; index < count; ++index) {
            if (!pooled[index]) continue;
            indices.push_back(index);
            shared.functions.push_back(std::move(*pooled[index]));
        }
        if (!indices.empty()) {
            auto emitted = x86_64::emit_managed_machine_assembly(shared, hir_module, manual, dynamic, subtarget, options, local);
            if (!messages.empty() || emitted.functions.size() != indices.size()) return {};
            for (std::size_t i = 0; i < indices.size(); ++i)
                functions[indices[i]]->assembly = std::move(emitted.functions[i]);
        }
        if (options.call_interfaces)
            list_call_interfaces(managed, hir_module, manual, dynamic, subtarget, options);
        mir::ManagedAssembly result;
        result.functions.reserve(count);
        for (auto& function : functions) result.functions.push_back(std::move(function->assembly));
        if (cache) cache->report(hits);
        return result;
    }

    bool verify_machine(
        const machine::Module& module, const Subtarget& base,
        const CompilerOptions&, Diagnostics& diagnostics) const override {
        bool valid = true;
        const auto frame_base = [](machine::Register reg) {
            return reg.kind == machine::RegisterKind::Physical && reg.id < 16 &&
                   reg.mode == machine::i64;
        };
        for (const auto& function : module.functions) {
            const auto& subtarget = function.target_override ? *function.target_override : base;
            if (!function.frame.program || !function.frame.program->addresses ||
                !frame_base(function.frame.program->addresses->local.base) ||
                !frame_base(function.frame.program->addresses->return_address.base) ||
                function.frame.program->stack_pointer !=
                    machine::Register::physical_register(
                        {find_register_view("rsp")->storage_id}, machine::i64)) {
                diagnostics.error(function.location,
                                  "x86-64 requires a frame program with resolved 64-bit stack addresses");
                valid = false;
            }
            for (const auto& slot : function.stack_slots) {
                if (!slot.hard_register ||
                    slot.hard_register->value < register_views().size()) {
                    continue;
                }
                diagnostics.error(
                    slot.location,
                    "x86-64 Machine IR contains an unknown hard-register "
                    "view " + std::to_string(slot.hard_register->value));
                valid = false;
            }
            machine::for_each_instruction(
                function, [&](const machine::Instruction& instruction) {
                    if (instruction.kind == machine::InstructionKind::Target &&
                        !describe_opcode(instruction.opcode)) {
                        diagnostics.error(
                            instruction.location,
                            "x86-64 Machine IR contains an unknown target "
                            "opcode " +
                                std::to_string(instruction.opcode.value));
                        valid = false;
                    }
                    if (!instruction.condition_predicate.empty() &&
                        !describe_opcode(instruction.condition_predicate)) {
                        diagnostics.error(
                            instruction.location,
                            "x86-64 Machine IR contains an unknown condition "
                            "opcode " +
                                std::to_string(instruction.condition_predicate.value));
                        valid = false;
                    }
                    const auto opcode = decode_opcode(instruction.opcode);
                    using machine::Register;
                    using machine::RegisterKind;
                    const auto physical = [](std::string_view name, machine::IntegerMode mode) {
                        return Register::physical_register({find_register_view(name)->storage_id}, mode);
                    };
                    const auto color = [&](Register reg) -> std::optional<machine::PhysicalRegisterId> {
                        return reg.kind == RegisterKind::Physical
                            ? std::optional(machine::PhysicalRegisterId{reg.id})
                            : function.virtual_register_assignments[reg.id];
                    };
                    const auto flags = Register::physical_register(flags_storage, machine::i64);
                    const auto bad_operands = [&] {
                        diagnostics.error(instruction.location,
                                          "illegal selected x86-64 operands");
                        valid = false;
                    };
                    for (const auto& operand : instruction.operands) {
                        if (const auto* address = std::get_if<machine::FrameAddressOperand>(&operand);
                            address && !frame_base(address->base))
                            bad_operands();
                    }
                    if (explicit_simd_form(instruction.opcode)) {
                        for (const auto& operand : instruction.operands) {
                            if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand)) {
                                const auto fixed = reg->value.kind == RegisterKind::Physical;
                                const auto present = std::ranges::find(instruction.defs, reg->value) != instruction.defs.end() ||
                                                     std::ranges::find(instruction.uses, reg->value) != instruction.uses.end();
                                if (!fixed || !present) bad_operands();
                            }
                        }
                    }
                    for (const auto& tie : instruction.ties) {
                        const auto output = color(instruction.defs[tie.definition]);
                        if (!output || output != color(instruction.uses[tie.use])) bad_operands();
                    }
                    if (opcode == Opcode::SpillSave || opcode == Opcode::SpillRestore) {
                        const bool reload = opcode == Opcode::SpillRestore;
                        const auto& registers = reload ? instruction.defs : instruction.uses;
                        if (registers.size() != 1 || instruction.operands.size() != (reload ? 1U : 2U)) {
                            bad_operands();
                            return;
                        }
                        const auto* slot = std::get_if<machine::StackSlotOperand>(&instruction.operands.front());
                        const auto reg = registers.front();
                        if (!slot || slot->mode != reg.mode || !color(reg) ||
                            !function.stack_slots[slot->slot.value].spill_for ||
                            instruction.may_load != reload || instruction.may_store == reload)
                            bad_operands();
                    }
                    if (opcode == Opcode::ScalarPointerLoad || opcode == Opcode::ScalarPointerStore ||
                        opcode == Opcode::ScalarIndexedLoad || opcode == Opcode::ScalarIndexedStore) {
                        const bool load = opcode == Opcode::ScalarPointerLoad ||
                                          opcode == Opcode::ScalarIndexedLoad;
                        const bool indexed = opcode == Opcode::ScalarIndexedLoad ||
                                             opcode == Opcode::ScalarIndexedStore;
                        const bool symbolic =
                            std::holds_alternative<machine::SymbolOperand>(instruction.operands.front());
                        if (instruction.defs.size() != (load ? 1U : 0U) ||
                            instruction.uses.size() != 0U + !symbolic + indexed + !load ||
                            std::ranges::any_of(instruction.uses, [&](Register reg) { return !color(reg); }) ||
                            (load && !color(instruction.defs.front())) ||
                            !instruction.clobbers.empty() || instruction.may_load != load ||
                            instruction.may_store == load) bad_operands();
                    }
                    if (opcode == Opcode::PhiMove || opcode == Opcode::PhiBits ||
                        opcode == Opcode::PhiExchange || opcode == Opcode::PhiLiteral || opcode == Opcode::PackedMove) {
                        const auto fixed = [](const machine::Operand& operand) {
                            const auto* reg = std::get_if<machine::RegisterOperand>(&operand);
                            return reg && reg->value.kind == RegisterKind::Physical;
                        };
                        if (instruction.operands.size() != 2) {
                            bad_operands();
                            return;
                        }
                        const auto& from = instruction.operands[0];
                        const auto& to = instruction.operands[1];
                        const bool from_home = std::holds_alternative<machine::StackSlotOperand>(from);
                        const bool to_home = std::holds_alternative<machine::StackSlotOperand>(to);
                        if ((!fixed(from) && !from_home &&
                             !(opcode == Opcode::PhiLiteral &&
                               std::holds_alternative<machine::ImmediateOperand>(from))) ||
                            (!fixed(to) && !to_home) || (from_home && to_home) ||
                            instruction.may_load != from_home || instruction.may_store != to_home)
                            bad_operands();
                    }
                    const bool packed_alu = opcode == Opcode::PackedAdd || opcode == Opcode::PackedSub ||
                        opcode == Opcode::PackedMul || opcode == Opcode::PackedDiv ||
                        opcode == Opcode::PackedAnd || opcode == Opcode::PackedOr ||
                        opcode == Opcode::PackedXor || opcode == Opcode::PackedFma ||
                        opcode == Opcode::PackedFma213 || opcode == Opcode::PackedFma231 ||
                        opcode == Opcode::PackedShl || opcode == Opcode::PackedShrU ||
                        opcode == Opcode::PackedShrS;
                    const bool packed_load = opcode == Opcode::PackedReload;
                    const bool packed_store = opcode == Opcode::PackedSpill;
                    const bool packed_copy = opcode == Opcode::PackedCopy || opcode == Opcode::PackedIntCopy;
                    if (packed_alu || packed_load || packed_store || packed_copy || opcode == Opcode::PackedZero) {
                        const auto& values = packed_store ? instruction.uses : instruction.defs;
                        if (values.empty()) { bad_operands(); return; }
                        const auto reg = values.front();
                        const auto width = reg.mode.bits;
                        const auto simd = [&](Register value) {
                            return value.kind == RegisterKind::Physical && value.mode == reg.mode &&
                                std::ranges::any_of(register_views(), [&](const auto& view) {
                                    return view.storage_id == value.id &&
                                           view.register_class == RegisterClass::simd;
                                });
                        };
                        if (!simd(reg) || (width != 128 && width != 256 && width != 512))
                            bad_operands();
                        if (packed_load || packed_store) {
                            const auto* slot = instruction.operands.empty() ? nullptr
                                : std::get_if<machine::StackSlotOperand>(&instruction.operands.front());
                            if (!slot || slot->mode != reg.mode ||
                                !function.stack_slots[slot->slot.value].spill_for ||
                                instruction.may_load != packed_load || instruction.may_store != packed_store)
                                bad_operands();
                        } else if (packed_alu || packed_copy || opcode == Opcode::PackedZero) {
                            const bool fma = opcode == Opcode::PackedFma ||
                                opcode == Opcode::PackedFma213 || opcode == Opcode::PackedFma231;
                            const bool memory = packed_alu && instruction.may_load;
                            const bool immediate = packed_alu && instruction.operands.size() == 2;
                            const auto operands = instruction.operands.size();
                            const bool incoming = memory && operands == 2 &&
                                std::holds_alternative<machine::AbiStackOperand>(instruction.operands[0]);
                            const auto inputs = memory ? (incoming ? 1U : operands == 3 ? 2U : 3U) :
                                packed_alu ? (fma ? 3U : immediate ? 1U : 2U) : packed_copy ? 1U : 0U;
                            const auto simd_uses = memory ? 1U : inputs;
                            if (instruction.uses.size() != inputs ||
                                (memory && (fma || (!incoming && operands != 3 && operands != 5))) ||
                                !std::ranges::all_of(instruction.uses | std::views::take(simd_uses), simd) ||
                                (fma && (instruction.ties.size() != 1 ||
                                         instruction.ties.front().definition != 0 ||
                                         instruction.ties.front().use != 0)))
                                bad_operands();
                        }
                    }
                    if (opcode == Opcode::X87SlotLoad || opcode == Opcode::X87SlotStore) {
                        const bool load = opcode == Opcode::X87SlotLoad;
                        if (instruction.operands.size() != 2) { bad_operands(); return; }
                        const auto* slot = std::get_if<machine::StackSlotOperand>(
                            &instruction.operands[load ? 0 : 1]);
                        const auto* reg = std::get_if<machine::RegisterOperand>(
                            &instruction.operands[load ? 1 : 0]);
                        if (!slot || slot->mode.bits != 80 || !reg || reg->value != physical("st0", {80}) ||
                            instruction.may_load != load || instruction.may_store == load)
                            bad_operands();
                    }
                    const bool divide = opcode == Opcode::Divide || opcode == Opcode::DivideSigned;
                    const bool multiply = opcode == Opcode::Product || opcode == Opcode::ProductSigned;
                    const bool sign = opcode == Opcode::DividendSign;
                    const bool zero = opcode == Opcode::DividendZero;
                    if (divide || multiply || sign || zero) {
                        if (instruction.defs.empty()) { bad_operands(); return; }
                        const auto mode = instruction.defs.front().mode;
                        const auto low = physical("rax", mode);
                        const auto high = physical("rdx", mode);
                        bool correct = mode.bits == 32 || mode.bits == 64;
                        if (sign || zero) {
                            correct &= instruction.defs == std::vector{high} &&
                                instruction.uses == (sign ? std::vector{low} : std::vector<Register>{}) &&
                                instruction.clobbers == (zero ? std::vector{flags} : std::vector<Register>{});
                        } else {
                            auto uses = std::vector{low};
                            if (divide) uses.push_back(high);
                            if (instruction.operands.size() != 1) { bad_operands(); return; }
                            const auto& operand = instruction.operands.front();
                            if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand)) {
                                uses.insert(uses.begin(), reg->value);
                                correct &= color(reg->value).has_value() && reg->value.mode == mode;
                            } else if (const auto* slot = std::get_if<machine::StackSlotOperand>(&operand)) {
                                correct &= instruction.may_load && slot->mode == mode;
                            } else correct = false;
                            correct &= instruction.defs == std::vector{low, high} &&
                                instruction.uses == uses && instruction.clobbers == std::vector{flags};
                        }
                        if (!correct) bad_operands();
                    }
                    if (opcode == Opcode::Shl || opcode == Opcode::ShrS || opcode == Opcode::ShrU ||
                        opcode == Opcode::Rotl || opcode == Opcode::Rotr) {
                        if (!instruction.defs.empty() && instruction.defs.front().mode.bits <= 64 &&
                            (instruction.ties.size() != 1 || instruction.ties.front().definition != 0 ||
                             instruction.ties.front().use != 0 || instruction.uses.size() != 2 ||
                             instruction.uses[1] != physical("rcx", machine::i8) ||
                             instruction.clobbers != std::vector{flags})) bad_operands();
                    }
                    if (opcode == Opcode::StringCopy || opcode == Opcode::StringFill) {
                        const bool copy = opcode == Opcode::StringCopy;
                        const auto destination = physical("rdi", machine::i64);
                        const auto source = copy ? physical("rsi", machine::i64)
                                                 : physical("rax", machine::i8);
                        const auto count = physical("rcx", machine::i64);
                        auto defs = std::vector{destination, count};
                        if (copy) defs.push_back(source);
                        if (instruction.defs != defs ||
                            instruction.uses != std::vector{destination, source, count, flags} ||
                            !instruction.may_store || instruction.may_load != copy) bad_operands();
                    }
                    const bool frame_opcode =
                        opcode == Opcode::FrameAdjust || opcode == Opcode::FrameCopy ||
                        opcode == Opcode::FrameSave || opcode == Opcode::FrameRestore ||
                        opcode == Opcode::FramePush || opcode == Opcode::FramePop;
                    if (frame_opcode != instruction.frame_effect.has_value()) {
                        diagnostics.error(instruction.location,
                                          "x86-64 frame opcode and effects disagree");
                        valid = false;
                        return;
                    }
                    if (!frame_opcode)
                        return;
                    const auto& effect = *instruction.frame_effect;
                    const bool push = opcode == Opcode::FramePush;
                    const bool pop = opcode == Opcode::FramePop;
                    const auto expected = opcode == Opcode::FrameAdjust
                                              ? machine::FrameOperation::AdjustStack
                                          : opcode == Opcode::FrameCopy
                                              ? machine::FrameOperation::CopyBase
                                          : opcode == Opcode::FrameSave || push
                                              ? machine::FrameOperation::Save
                                              : machine::FrameOperation::Restore;
                    const auto base_valid = [&](machine::Register reg) {
                        return reg.id < 16 && reg.mode.bits == 64;
                    };
                    const bool transfer = expected == machine::FrameOperation::Save ||
                                          expected == machine::FrameOperation::Restore;
                    if (effect.operation != expected || !base_valid(effect.base) ||
                        (effect.destination && !base_valid(*effect.destination)) ||
                        (transfer && effect.transfers.size() != 1) ||
                        effect.update != (push  ? machine::FrameUpdate::BeforeMemory
                                          : pop ? machine::FrameUpdate::AfterMemory
                                                : machine::FrameUpdate::None) ||
                        ((push || pop) && effect.stack_delta != (push ? -8 : 8)) ||
                        std::any_of(effect.transfers.begin(), effect.transfers.end(),
                                    [&](const machine::FrameTransfer& item) {
                                        const bool gpr = item.reg.id < 16 &&
                                                         item.reg.mode.bits == 64;
                                        const auto bits = item.reg.mode.bits;
                                        const bool simd = item.reg.id >= 16 &&
                                            item.reg.id < 48 &&
                                            (item.reg.id < 32 ||
                                             (subtarget.has_feature(Feature::Avx512f) &&
                                              (bits == 512 || subtarget.has_feature(Feature::Avx512vl)))) &&
                                            (bits == 128 ||
                                             (bits == 256 && subtarget.has_feature(Feature::Avx)) ||
                                             (bits == 512 && subtarget.has_feature(Feature::Avx512f)));
                                        const bool mask = bits == 64 && subtarget.has_feature(Feature::Avx512f) &&
                                            item.reg.id >= find_register_view("k0")->storage_id &&
                                            item.reg.id <= find_register_view("k7")->storage_id;
                                        return (!gpr && !simd && !mask) ||
                                               ((push || pop) &&
                                                (!gpr || item.offset != 0));
                                    }) ||
                        (opcode == Opcode::FrameAdjust
                             ? instruction.clobbers !=
                                   std::vector<machine::Register>{
                                       machine::Register::physical_register(
                                           flags_storage, machine::i64)}
                             : !instruction.clobbers.empty())) {
                        diagnostics.error(instruction.location,
                                          "illegal selected x86-64 frame instruction");
                        valid = false;
                    }
                });
        }
        return valid;
    }

    mir::ManagedAssembly emit_machine_assembly(
        machine::Module& machine_module,
        const mir::ManagedModule& managed_module,
        const hir::Module& hir_module,
        const Subtarget& subtarget, const CompilerOptions& options,
        Diagnostics& diagnostics) const override {
        return emit_machine(machine_module, managed_module, hir_module,
                            subtarget, options, nullptr, diagnostics);
    }

    mir::ManagedAssembly emit_machine_assembly_with_debug(
        machine::Module& machine_module,
        const mir::ManagedModule& managed_module,
        const hir::Module& hir_module,
        const Subtarget& subtarget, const CompilerOptions& options,
        native::DebugInfo& debug, Diagnostics& diagnostics) const override {
        return emit_machine(machine_module, managed_module, hir_module,
                            subtarget, options, &debug, diagnostics);
    }

private:
    mir::ManagedAssembly emit_machine(
        machine::Module& machine_module,
        const mir::ManagedModule& managed_module,
        const hir::Module& hir_module,
        const Subtarget& subtarget, const CompilerOptions& options,
        native::DebugInfo* debug, Diagnostics& diagnostics) const {
        const auto manual_plans = build_manual_abi_plans(
            hir_module, subtarget.target(), subtarget, options, diagnostics,
            &managed_module);
        if (diagnostics.errors() != 0) return {};
        const auto dynamic_plans = build_dynamic_abi_plans(
            managed_module, hir_module, manual_plans, subtarget, options,
            diagnostics);
        if (diagnostics.errors() != 0) return {};
        return emit_managed_machine_assembly(
            machine_module, hir_module, manual_plans, dynamic_plans,
            subtarget, options, diagnostics, debug);
    }
};

} // namespace

const TargetBackend& backend() {
    static const Backend result;
    return result;
}

} // namespace cross::x86_64
