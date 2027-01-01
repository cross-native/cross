// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/function_cache.hpp"

#include "backend/native/debug_info.hpp"
#include "backend/native/machine_pipeline.hpp"
#include "model/model.hpp"
#include "target/backend.hpp"

#include <cstdlib>
#include <fstream>
#include <set>

namespace cross::native {
namespace {

class Encoder {
public:
    std::string bytes;
    void number(std::uint64_t value) {
        while (value >= 128) {
            bytes.push_back(static_cast<char>(0x80 | (value & 127)));
            value >>= 7;
        }
        bytes.push_back(static_cast<char>(value));
    }
    void put(std::string_view value) { number(value.size()); bytes += value; }
    void put(const std::string& value) { put(std::string_view(value)); }
    template<class... T> void fields(const T&... value) { (put(value), ...); }
    template<class T> requires (std::is_enum_v<T> || std::is_integral_v<T>)
    void put(T value) { number(static_cast<std::uint64_t>(value)); }
    template<class T> requires requires (T id) { id.value; }
    void put(T id) { put(id.value); }
    template<class A, class B> void put(const std::pair<A,B>& p) { fields(p.first, p.second); }
    template<class T> requires requires (const T& t) { t.has_value(); }
    void put(const T& value) {
        put(value.has_value());
        if (value) put(*value);
    }
    template<class T> void put(const Rare<T>& value) {
        put(value.get() != nullptr);
        if (value.get()) put(*value.get());
    }
    template<class T, template<class...> class List>
        requires (std::is_same_v<List<T>, std::vector<T>> || std::is_same_v<List<T>, CompactVector<T>>)
    void put(const List<T>& values) {
        number(values.size());
        for (const auto& value : values) put(value);
    }
    void put(const SourceLocation& loc) {
        auto position = [&](const SourceLocation& p) {
            put(p.valid());
            if (!p.valid()) return;
            auto [it, inserted] = files.try_emplace(p.file, files.size());
            number(it->second);
            if (inserted) put(p.file->filename());
            fields(p.offset, p.line, p.column, p.discriminator, p.inline_origin);
        };
        position(loc);
        if (loc.valid()) {
            put(loc.file->source_unit_at(loc.line));
            position(written_location(loc));
        }
    }
    void put(const mir::InterfaceRegisters& fn) { put(fn != nullptr); }
    void put(const UInt128& value) { fields(value.low, value.high); }
    void put(const PrivateCallSummary& s) { fields(s.clobbers, s.kept_bits, s.result_width); }
    void put(const hir::DefinedRecords& r) {
        // The shared record layout table determines the placement for this ID.
        put(r.element != nullptr);
        if (r.element) put(r.element->record);
        fields(r.count, r.stride);
    }
    void put(const hir::Parameter& p) {
        fields(p.name, p.type, p.mode, p.physical_location);
    }
    void put(const hir::FunctionSignature& s) {
        fields(s.result_type, s.parameters, s.abi, s.variadic, s.result_location,
               s.clobbers, s.stack_cleanup);
    }
    void put(const hir::VariadicBinding& b) {
        fields(b.name, b.type, b.state, b.fields, b.record_bytes, b.record_alignment);
    }
    void put(const mir::ManagedFunction& node) {
        const auto& [target_override, interface_registers, private_call_ranges, inline_listing_estimate, naked_stack_bytes, source,
            location, result_type, entry, parameters, slots, values, effects, blocks, body_labels,
            inline_sites, debug_variables, debug_bindings] = node;
        // Scalar optimization has already consumed the range seeds.
        (void)private_call_ranges;
        // The inliner estimates body bytes for the driver's listing. Native
        // selection and its side outputs never read that observation.
        (void)inline_listing_estimate;
        fields(interface_registers, naked_stack_bytes, source, location, result_type, entry,
            parameters, slots, values, effects, blocks, body_labels, inline_sites, debug_variables,
            debug_bindings);
    }
    void put(const mir::ManagedSlot& node) {
        const auto& [id, location, type, name, physical_location, is_volatile, address_taken,
            live_on_return, minimum_alignment, source_parameter, declared, provides_storage,
            distinct, result, rounded_alignment, variadic_binding] = node;
        fields(id, location, type, name, physical_location, is_volatile, address_taken,
            live_on_return, minimum_alignment, source_parameter, declared, provides_storage,
            distinct, result, rounded_alignment, variadic_binding);
    }
    void put(const mir::ManagedValue& node) {
        const auto& [integer, integer_high, location, operands, call_arguments, incoming, access_offset,
            bit_field_region, lane_access, rare, id, type, parameter_index, parameter_byte_offset,
            inline_site, effect_input, effect_output, slot, callee, call_signature, label, object,
            memory_alignment, access_record, access_begin, access_end, instruction_form, call_probe,
            type_classes, variadic_state, kind, unary, binary, cast, intrinsic, atomic, memory_order,
            failure_order, is_volatile_access, must_tail, bound, undefines_memory, keep_in_loop,
            array_bounds_trap, partial_update_read, copy_out_read, aggregate_initializer_store,
            parameter_address, parameter_stack_address, parameter_memory, parameter_unused,
            parameter_fields] = node;
        // These markers are only read by the MIR optimizer.
        (void)bound;
        (void)keep_in_loop;
        (void)array_bounds_trap;
        fields(id, type, kind, unary, binary, cast, intrinsic, atomic, memory_order,
            failure_order, is_volatile_access, must_tail, undefines_memory,
            partial_update_read, copy_out_read, aggregate_initializer_store,
            parameter_address, parameter_stack_address, parameter_memory, parameter_unused, parameter_fields,
            parameter_index, parameter_byte_offset, integer, integer_high, location, inline_site, operands,
            call_arguments, incoming, effect_input, effect_output, slot, callee, call_signature,
            label, object, memory_alignment, type_classes, access_record, access_offset, access_begin, access_end,
            bit_field_region, lane_access, variadic_state, instruction_form, call_probe, rare);
    }
    void put(const mir::FixedOperand& node) {
        fields(node.reg, node.index, node.displacement, node.scale, node.memory);
    }
    void put(const mir::ManagedValue::RareMembers& node) {
        const auto& [fixed_operands, patch_sink, patch_initial_address, patch_id, interleave, lanes16, lanes24] = node;
        fields(fixed_operands, patch_sink, patch_initial_address, patch_id, interleave, lanes16, lanes24);
    }
    void put(const mir::ManagedEffect& node) {
        const auto& [id, location, kind, input, operation, incoming] = node;
        fields(id, location, kind, input, operation, incoming);
    }
    void put(const mir::ManagedBlock& node) {
        const auto& [id, location, values, predecessors, terminator, effect, probes, copies_priced, entered] = node;
        (void)copies_priced; (void)entered; // Consumed before instruction selection.
        fields(id, location, values, predecessors, terminator, effect, probes);
    }
    void put(const mir::ProbeOrigin& node) {
        const auto& [id, site, kind] = node;
        fields(id, site, kind);
    }
    void put(const mir::ManagedTerminator& node) {
        const auto& [kind, location, value, successors, effect, inline_site, in_memory,
            memory_alignment, naked_must_tail] = node;
        fields(kind, location, value, successors, effect, inline_site, in_memory,
            memory_alignment, naked_must_tail);
    }
    void put(const mir::ManagedLabel& node) {
        const auto& [label, block, external] = node;
        fields(label, block, external);
    }
    void put(const mir::InlineSite& node) {
        const auto& [callee, location, parent, call_probe] = node;
        // Inline ancestry needs the stable entity identity. Target selection
        // sees the already resolved block counts; actual calls add HIR facts.
        fields(callee.value, location, parent, call_probe);
    }
    void put(const mir::DebugArgument& node) {
        const auto& [kind, value] = node;
        fields(kind, value);
    }
    void put(const mir::DebugVariable& node) {
        const auto& [name, type, location, parameter, slot, inline_site, origin, fragment,
            argument, output_channel, constant_storage] = node;
        fields(name, type, location, parameter, slot, inline_site, origin, fragment, argument,
               output_channel, constant_storage);
    }
    void put(const mir::DebugBinding& node) {
        const auto& [variable, value, block, after, before, constant] = node;
        fields(variable, value, block, after, before, constant);
    }
    void put(const mir::DebugFragment& node) {
        const auto& [variable, offset, extent] = node;
        fields(variable, offset, extent);
    }
    void put(const mir::ManagedValue::BitFieldRegion& node) {
        const auto& [width, offset] = node;
        fields(width, offset);
    }
    void put(const mir::ManagedValue::LaneAccess& node) {
        const auto& [index] = node;
        fields(index);
    }
    void put(const mir::PhiIncoming& node) {
        const auto& [predecessor, value] = node;
        fields(predecessor, value);
    }
    void put(const mir::CallArgument& node) {
        const auto& [value, cell, type, unnamed, in_memory, memory_alignment, native_piece_count, prepared]
            = node;
        fields(value, cell, type, unnamed, in_memory, memory_alignment, native_piece_count, prepared);
    }
    void put(const mir::EffectIncoming& node) {
        const auto& [predecessor, effect] = node;
        fields(predecessor, effect);
    }
    void put(const mir::PatchSink& node) {
        const auto& [object, offset, representation, storage_bytes] = node;
        fields(object, offset, representation, storage_bytes);
    }
    void put(const data::AddressConstant& node) {
        const auto& [kind, object, function, label, addend] = node;
        fields(kind, object, function, label, addend);
    }
    void put(const hir::VariadicBinding::Field& node) {
        const auto& [state, type, offset] = node;
        fields(state, type, offset);
    }
    void put(const sample::BlockCount& node) {
        const auto& [executions, observed, partition_hint, unprofiled] = node;
        fields(executions, observed, partition_hint, unprofiled);
    }
    void put(const mir::FunctionEffects& node) {
        const auto& [known, reads_inaccessible, writes_inaccessible, writes_other, other_kinds,
                     other_objects, writes_through, captures, reads_through, read_objects,
                     private_reads, private_writes, memory_barrier] = node;
        fields(known, reads_inaccessible, writes_inaccessible, writes_other, other_kinds,
               other_objects, writes_through, captures, reads_through, read_objects,
               private_reads, private_writes, memory_barrier);
    }
    void put(const mir::WrittenKind& node) {
        const auto& [type_classes, record, range, defined] = node;
        fields(type_classes, record, range, defined);
    }
    void put(const AddressSpaceEntry& node) {
        const auto& [number, pointer_bits, null_low, null_high, generic, readable, writable,
            executable, volatile_by_default, abi_transport, native_lowering, canonical_name,
            base, base_object, byte_order, source] = node;
        // The model's origin is diagnostic text.
        (void)source;
        fields(number, pointer_bits, null_low, null_high, generic, readable, writable,
               executable, volatile_by_default, abi_transport, native_lowering, canonical_name,
               base, base_object, byte_order);
    }
    void put(const DataBaseOptions& node) {
        const auto& [name, base, sections, max_size, writable, readonly, literal, external] =
            node;
        fields(name, base, sections, max_size, writable, readonly, literal, external);
    }
    void put(hir::FunctionId id) { number(id.value); functions.insert(id.value); }
    void put(hir::ObjectId id) { number(id.value); objects.insert(id.value); }
    void put(hir::LabelId id) { number(id.value); labels.insert(id.value); }
    std::set<std::uint32_t> functions, objects, labels;
private:
    std::unordered_map<const SourceFile*, std::size_t> files;
};

void parameter_locations(Encoder& out, const std::vector<hir::Parameter>& parameters) {
    for (const auto& p : parameters) out.put(p.location);
}

void function_facts(Encoder& out, const hir::Function& f) {
    // Keep native symbol and location facts. The driver owns source spellings.
    out.fields(f.id, f.location, f.source_unit, f.unit_index, f.unit_ordinal,
               f.clone_of, f.link_symbol, f.linkage, f.result_type, f.parameters, f.result_location,
               f.abi, f.abi_contract, f.abi_explicit, f.address_taken, f.section, f.minimum_alignment,
               f.visibility, f.weak, f.mergeable, f.alias_target, f.weakref_target, f.fixed_address,
               f.temperature, f.used, f.retain, f.no_stack_protector, f.no_sanitize, f.clobbers,
               f.dynamic_registered_abi, f.dynamic_registers, f.dynamic_free,
               f.dynamic_save_if_written, f.dynamic_save_budget, f.dynamic_keep_full, f.dynamic_outputs,
               f.dynamic_unread, f.dynamic_promoted, f.variadic, f.variadic_bindings, f.naked, f.exception_behavior,
               f.ownership, f.labels);
    parameter_locations(out, f.parameters);
    for (const auto& b : f.variadic_bindings) out.put(b.location);
    const auto declaration = [&](const FunctionDecl* decl) {
        out.put(decl != nullptr);
        if (!decl) return;
        out.number(decl->attributes.size());
        for (const auto& a : decl->attributes) out.fields(a.name, a.arguments);
    };
    declaration(f.definition);
    out.number(f.declarations.size());
    for (const auto* decl : f.declarations) declaration(decl);
}

class Reader {
public:
    explicit Reader(std::string_view bytes) : bytes_(bytes) {}
    std::optional<std::uint64_t> number() {
        std::uint64_t value = 0;
        for (unsigned shift = 0; shift < 64 && !bytes_.empty(); shift += 7) {
            const auto c = static_cast<unsigned char>(bytes_.front());
            bytes_.remove_prefix(1);
            if (shift == 63 && c > 1) return {};
            value |= static_cast<std::uint64_t>(c & 127) << shift;
            if (c < 128) return value;
        }
        return {};
    }
    std::optional<std::string_view> string() {
        const auto length = number();
        if (!length || *length > bytes_.size()) return {};
        auto result = bytes_.substr(0, *length);
        bytes_.remove_prefix(*length);
        return result;
    }
    bool empty() const { return bytes_.empty(); }
private:
    std::string_view bytes_;
};

} // namespace

// Charge both strings and a map node, including tree links and allocation
// overhead. Copy only their used bytes into retained storage.
auto FitFunctionCache::open(std::string_view context) -> Records* {
    if (auto found = contexts_.find(context); found != contexts_.end()) return &found->second;
    const auto charge = context.size() + sizeof(decltype(contexts_)::value_type) + 64;
    if (charge > available_) return nullptr;
    available_ -= charge;
    return &contexts_.try_emplace(std::string(context)).first->second;
}

std::string_view FitFunctionCache::read(const Records& records, std::string_view key) {
    std::lock_guard lock(mutex_);
    const auto found = records.find(key);
    return found == records.end() ? std::string_view{} : found->second;
}

void FitFunctionCache::store(Records& records, std::string_view key, std::string_view payload) {
    const auto charge = key.size() + payload.size() + sizeof(Records::value_type) + 64;
    std::lock_guard lock(mutex_);
    if (charge <= available_ && records.try_emplace(std::string(key), payload).second)
        available_ -= charge;
}

FunctionCache::FunctionCache(const hir::Module& hir, const Subtarget& target,
                             const CompilerOptions& options) : disk_(options), fit_(options.fit_function_cache) {
    Encoder out;
    out.put(std::string_view("cross-native-v7"));
    out.put(options.model_text);
    out.fields(options.target, target.target().architecture, target.object_format(), target.abi(), target.cpu(), target.tune(), target.enabled_features(),
               options.cpu_facts, options.profile, options.fixed_registers, options.reserved_registers,
               options.file_prefix_maps, options.data_bases, options.floating_environment.traps,
               options.floating_environment.behavior, options.floating_environment.flush_denormal_results,
               options.if_conversion_limit_explicit, options.if_conversion_memory_limit_explicit,
               options.inhibit_warnings, options.warning_severities.size());
    // Sparse fit probes override the materialized controls after options
    // have been resolved. These are the values the native passes consume.
    out.fields(options.optimize_for, options.risc_cisc_balance, options.function_alignment,
               options.loop_alignment, options.function_sections, options.data_sections,
               options.merge_constants, options.position_independent, options.pie, options.use_plt,
               options.semantic_interposition, options.direct_external_data, options.unwind_tables,
               options.asynchronous_unwind_tables, options.elide_noreturn_saves, options.shrink_wrap,
               options.shrink_wrap_separate, options.stack_reuse, options.unwind_model, options.code_model,
               options.fast_math, options.fp_contract, options.finite_math_only, options.signed_zeros,
               options.stack_usage, options.omit_frame_pointer, options.ipa_ra, options.private_abi,
               options.ipa_cp_clone, options.inline_functions_called_once, options.ipa_modref);
    for (const auto& w : options.warning_severities) out.fields(w.name, w.error);
    std::map<std::string, ResolvedOption> settings(options.resolved_options.begin(), options.resolved_options.end());
    settings.erase("f.incremental-cache");
    settings.erase("f.incremental-cache-size");
    settings.erase("f.inline-group-growth");
    // The driver builds the source-name table from current HIR after native emission.
    settings.erase("f.emit-source-names");
    out.number(settings.size());
    for (const auto& [name, setting] : settings) {
        out.fields(name, setting.origin, setting.value.index());
        std::visit([&](const auto& value) { out.put(value); }, setting.value);
    }
    const auto& registry = model_registry();
    out.number(registry.abis().size());
    for (const auto& abi : registry.abis()) out.fields(abi.id, abi.canonical_name);
    out.fields(target.target().address_spaces, registry.address_spaces());
    out.fields(hir.address_bits, hir.natural_alignment_limit, hir.vector_alignment_limit, hir.default_abi, hir.first_patch_identity);
    out.number(hir.retained_code_sections.size());
    for (const auto& section : hir.retained_code_sections) out.put(section);
    // Whole-group layout is needed for record containment, including records
    // absent from the MIR. IDs in a job are relative to these ordered tables.
    std::unordered_map<NominalTypeKey, std::size_t, NominalTypeKeyHash> identities;
    const auto nominal = [&](const NominalTypeKey& key) {
        out.fields(identities.try_emplace(key, identities.size()).first->second,
                   key.canonical_name(TypeSpelling::Identity), key.canonical_name(TypeSpelling::Mangling));
    };
    out.number(hir.types.size());
    for (const auto& t : hir.types) {
        nominal(t.nominal_key());
        out.fields(t.kind, t.builtin, t.pointee, t.is_const, t.is_volatile, t.nominal_name,
                   t.element, t.lanes, t.scalable, t.is_atomic, t.record, t.function,
                   t.is_restrict, t.may_alias, t.address_space, t.byte_order, t.alignment);
    }
    // Type::record selects the effective view. The record table includes the
    // ordered views with their own IDs, byte order and member layouts.
    out.number(hir.records.size());
    for (const auto& r : hir.records) {
        nominal(r.source_key);
        out.fields(r.id, r.byte_order, r.source_name, r.is_union, r.complete, r.packed,
                   r.alignment_complete,
                   r.explicit_alignment, r.size, r.alignment, r.members.size());
        for (const auto& m : r.members)
            out.fields(m.name, m.type, m.offset, m.alignment, m.bit_width, m.bit_offset, m.unit_bytes, m.packed, m.embedded);
        out.number(r.flexible.has_value());
        if (r.flexible) out.fields(r.flexible->type, r.flexible->offset);
    }
    // The standalone audit also consults the group's declarations by name.
    out.number(hir.functions.size());
    for (const auto& f : hir.functions)
        out.fields(f.link_symbol, f.source_unit, f.unit_index, f.unit_ordinal);
    out.number(hir.objects.size());
    for (const auto& o : hir.objects) out.put(o.link_symbol);
    out.number(hir.labels.size());
    for (const auto& l : hir.labels)
        out.fields(l.id, l.owner, l.link_symbol, l.is_global, l.address_taken, l.definition != nullptr);
    if (fit_) records_ = fit_->open(out.bytes);
    else directory_ = disk_.open(out.bytes);
    const auto* verify = std::getenv("CROSS_VERIFY_INCREMENTAL_CACHE");
    verify_ = verify && std::string_view(verify) == "1";
}

FunctionKey FunctionCache::key(const FunctionInputs& inputs) const {
    const auto& hir = inputs.hir;
    const auto* effects = inputs.effects;
    Encoder out;
    if (const auto* cpu = inputs.body.target_override)
        out.fields(cpu->cpu(), cpu->tune(), cpu->enabled_features());
    out.fields(inputs.body, inputs.called, inputs.counts, effects != nullptr, inputs.callees.size());
    for (const auto& [id, summary] : inputs.callees) {
        out.fields(id, summary);
        if (effects) out.put(effects->functions.at(id));
    }
    std::set<std::uint32_t> signatures;
    for (const auto& value : inputs.body.values)
        if (value.call_signature) signatures.insert(value.call_signature->value);
    out.number(signatures.size());
    for (auto id : signatures) {
        const auto& signature = hir.type({id}).function;
        out.fields(id, signature.has_value());
        if (signature) parameter_locations(out, signature->parameters);
    }
    // A label contributes its owner's identity and position in the label
    // table. Address constants also carry typed entity IDs.
    std::set<std::uint32_t> functions, labels;
    while (functions.size() != out.functions.size() || labels.size() != out.labels.size()) {
        for (auto id : out.functions)
            if (functions.insert(id).second) function_facts(out, hir.function({id}));
        for (auto id : out.labels) {
            if (!labels.insert(id).second) continue;
            const auto& l = hir.labels.at(id);
            out.fields(l.id, l.owner, l.link_symbol, l.is_global, l.address_taken, l.definition != nullptr);
        }
    }
    for (auto id : out.objects) {
        const auto& o = hir.object({id});
        out.fields(o.id, o.source_unit, o.unit_index, o.link_symbol, o.linkage,
                   o.type, o.section, o.table_entry, o.minimum_alignment, o.visibility, o.weak,
                   o.alias_target, o.weakref_target, o.fixed_address, o.is_thread_local, o.tls_model,
                   o.literal, o.data_base, o.discarded, o.provides_storage, o.definition != nullptr,
                   o.function_local_static());
        if (effects) {
            out.put(static_cast<bool>(effects->named_objects.at(id)));
            out.put(static_cast<bool>(effects->private_objects.at(id)));
        }
    }
    return {std::move(out.bytes), std::move(out.functions), std::move(out.objects),
            std::move(out.labels), std::move(signatures)};
}

std::optional<FunctionResult> FunctionCache::read(std::string_view key, hir::FunctionId id) const {
    std::optional<incremental::DiskCache::Record> record;
    std::string_view payload;
    if (records_) {
        payload = fit_->read(*records_, key);
        if (payload.empty()) return {};
    } else {
        record = disk_.read(directory_, key);
        if (!record) return {};
        Reader file(record->bytes);
        if (file.string() != key) return {};
        const auto bytes = file.string();
        const auto hash = file.number();
        if (!bytes || !hash || !file.empty() || incremental::digest(*bytes) != *hash) return {};
        payload = *bytes;
    }
    Reader in(payload);
    const auto text = in.string();
    const auto stack = in.number(), dynamic = in.number(), summarized = in.number();
    if (!text || !stack || !dynamic || *dynamic > 1 || !summarized || *summarized > 1) return {};
    FunctionResult result{{id, std::string(*text), {*stack, *dynamic != 0}}, {}, {}};
    if (*summarized) {
        const auto count = in.number();
        if (!count || *count > 256) return {};
        auto& summary = result.summary.emplace();
        for (std::uint64_t i = 0; i < *count; ++i) {
            const auto reg = in.number();
            if (!reg || *reg > UINT32_MAX) return {};
            summary.clobbers.push_back({static_cast<std::uint32_t>(*reg)});
        }
        const auto kept = in.number();
        if (!kept || *kept > UINT16_MAX) return {};
        summary.kept_bits = static_cast<std::uint16_t>(*kept);
        const auto width = in.number();
        if (!width || *width > 64) return {};
        summary.result_width = static_cast<std::uint16_t>(*width);
    }
    const auto private_layout = in.number(), kept_count = in.number();
    if (!private_layout || *private_layout > 1 || !kept_count || *kept_count > 256) return {};
    result.interface.private_layout = *private_layout != 0;
    for (std::uint64_t i = 0; i < *kept_count; ++i) {
        auto name = in.string();
        if (!name) return {};
        result.interface.kept.emplace_back(*name);
    }
    if (!in.empty()) return {};
    if (record) record->hit();
    return result;
}

void FunctionCache::store(std::string_view key, const FunctionResult& result) const {
    Encoder payload;
    payload.fields(result.assembly.text, result.assembly.stack.bytes,
                   result.assembly.stack.dynamic, result.summary,
                   result.interface.private_layout, result.interface.kept);
    if (records_) {
        fit_->store(*records_, key, payload.bytes);
        return;
    }
    Encoder record;
    record.fields(key, payload.bytes, incremental::digest(payload.bytes));
    disk_.store(directory_, key, record.bytes);
}

void FunctionKey::append(std::string_view extra) {
    Encoder framed;
    framed.put(extra);
    bytes += framed.bytes;
}

void FunctionKey::append(const std::map<std::uint32_t, std::optional<PrivateCallSummary>>& summaries) {
    Encoder framed;
    framed.number(summaries.size());
    for (const auto& [id, summary] : summaries) framed.fields(id, summary);
    append(framed.bytes);
}

FunctionKey::ReadScope::ReadScope(const FunctionKey& key)
    : reads{key.functions, key.objects, false, &key.labels},
      outer(std::exchange(hir::EntityReads::active, &reads)) {}

FunctionKey::ReadScope::~ReadScope() { hir::EntityReads::active = outer; }

std::string_view uncached_job(const CompilerOptions& options, const Subtarget& target,
                              bool shared_output) {
    if (!options.whole_program) return "the compilation is not -fwhole-program";
    if (!options.function_sections) return "-ffunction-sections is off";
    if (target.object_format() != ObjectFormat::Elf) return "the object format is not ELF";
    if (options.debug_info) return "-g is given";
    if (shared_output) return "several compilation groups share one output";
    if (!options.print_machine_after.empty()) return "--print-machine-after is given";
    if (target.lacks_instructions()) return "the -march CPU lacks instructions that its features allow";
    return {};
}

void note_uncached(const CompilerOptions& options, Diagnostics& diagnostics, std::string_view reason) {
    if (!resolved_text(options, "f.incremental-cache").empty())
        diagnostics.command_note("-fincremental-cache has no effect: " + std::string(reason));
}

bool cacheable_functions(const TargetBackend& backend, const mir::ManagedModule& managed,
                         const hir::Module& hir, const Subtarget& target,
                         const CompilerOptions& options, Diagnostics& diagnostics) {
    if (!options.whole_program || !options.function_sections ||
        (!options.fit_function_cache && resolved_text(options, "f.incremental-cache").empty())) return false;
    // The driver notes the reasons that hold for every group.
    if (!uncached_job(options, target, options.section_group != 0).empty()) return false;
    std::string reason;
    if (!managed.probe_functions.empty()) reason = "sample probes are inserted";
    for (const auto& body : managed.functions) {
        if (!reason.empty()) break;
        const auto& name = hir.functions[body.source.value].source_name;
        if (body.interface_registers && body.interface_registers != backend.interface_registers())
            reason = "function '" + name + "' has its own interface registers";
        else if (std::ranges::any_of(body.values, [](const auto& value) { return value.rare->patch_sink.has_value(); }))
            reason = "function '" + name + "' contains a patch site";
    }
    if (reason.empty()) return true;
    note_uncached(options, diagnostics, reason);
    return false;
}

std::optional<FunctionResult> FunctionCache::evaluate(
    const FunctionKey& key, const hir::Function& entity, Diagnostics& local, unsigned char& hit,
    const std::function<std::optional<FunctionResult>(Diagnostics&)>& compile) const {
    auto previous = read(key.bytes, entity.id);
    hit = previous.has_value();
    if (previous && !verify_) return previous;

    DiagnosticBuffer messages;
    Diagnostics fresh(local, messages);
    std::optional<FunctionResult> actual;
    FunctionKey::ReadScope scope(key);
    try {
        actual = compile(fresh);
    } catch (const UnmodeledCacheRead&) {
        if (previous) throw CacheVerificationFailure{entity.link_symbol};
        throw;
    }
    if (previous) {
        if (!actual || scope.reads.outside || !messages.empty() || actual->assembly.unit_literals ||
            actual->assembly.text != previous->assembly.text ||
            actual->assembly.stack.bytes != previous->assembly.stack.bytes ||
            actual->assembly.stack.dynamic != previous->assembly.stack.dynamic ||
            actual->summary != previous->summary || actual->interface != previous->interface)
            throw CacheVerificationFailure{entity.link_symbol};
        return previous;
    }
    if (scope.reads.outside) throw UnmodeledCacheRead{};
    messages.replay(local);
    if (actual && !actual->assembly.unit_literals && messages.empty()) store(key.bytes, *actual);
    return actual;
}

void FunctionCache::report(std::span<const unsigned char> hits) const {
    if (const auto* path = std::getenv("CROSS_INCREMENTAL_CACHE_STATS")) {
        const auto count = static_cast<std::size_t>(std::ranges::count(hits, 1));
        std::ofstream(path, std::ios::app) << count << ' ' << hits.size() - count << ' '
                                           << (verify_ ? count : 0) << '\n';
    }
}

} // namespace cross::native
