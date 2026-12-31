// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "middle/mir_fit_cache.hpp"

#include "common/incremental_cache.hpp"
#include "common/sample_profile.hpp"
#include "common/options.hpp"
#include "common/workers.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_call_fields.hpp"
#include "middle/mir_fit_fields.hpp"
#include "target/subtarget.hpp"

#include <array>
#include <atomic>
#include <cstdlib>
#include <fstream>
#include <mutex>

namespace cross::mir {
namespace {

struct Key {
    std::string bytes;
    std::set<std::uint32_t> functions, objects, labels;
    std::vector<const SourceFile*> source_files;
};

// Keys compare framed fields in full. Persistent keys describe the source
// positions and their file identities. Payloads name files by ordinal.
struct KeyWriter {
    enum class Locations { Address, PortableKey, Payload };
    Key key;
    Locations locations{Locations::Address};
    bool fixed_anchors{};
    bool valid{true};
    std::unordered_map<const SourceFile*, std::size_t> files;
    std::unordered_map<const void*, std::size_t> identities;

    void anchor(std::vector<const SourceFile*> anchors) {
        fixed_anchors = true;
        for (const auto* file : anchors) files.emplace(file, files.size() + 1);
        key.source_files = std::move(anchors);
    }

    template<class... T> void operator()(const T&... fields) { (put(fields), ...); }

    template<class T> requires (std::is_enum_v<T> || std::is_integral_v<T>)
    void put(T field) {
        auto bits = static_cast<std::uint64_t>(field);
        while (bits >= 128) {
            key.bytes.push_back(static_cast<char>(0x80 | (bits & 127)));
            bits >>= 7;
        }
        key.bytes.push_back(static_cast<char>(bits));
    }
    template<class T> requires requires (T id) { id.value; } &&
        (!requires (KeyWriter& out, const T& node) { mir_fields(out, node); })
    void put(T id) { put(id.value); }
    template<class T> requires requires (KeyWriter& out, const T& node) { mir_fields(out, node); }
    void put(const T& node) { mir_fields(*this, node); }
    template<class T> requires requires (const T& t) { t.has_value(); }
    void put(const T& field) {
        put(field.has_value());
        if (field) put(*field);
    }
    template<class T> void put(const Rare<T>& field) {
        put(field.get() != nullptr);
        if (field.get()) put(*field.get());
    }
    template<class T, template<class...> class List>
        requires (std::is_same_v<List<T>, std::vector<T>> || std::is_same_v<List<T>, CompactVector<T>>)
    void put(const List<T>& field) {
        put(field.size());
        for (const auto& value : field) put(value);
    }
    template<class A, class B> void put(const std::pair<A, B>& field) {
        (*this)(field.first, field.second);
    }
    void put(std::string_view text) {
        put(text.size());
        key.bytes.append(text);
    }
    void put(hir::FunctionId id) { put(id.value); key.functions.insert(id.value); }
    void put(hir::ObjectId id) { put(id.value); key.objects.insert(id.value); }
    void put(hir::LabelId id) { put(id.value); key.labels.insert(id.value); }
    template<class T> void put(T* pointer) {
        put(locations == Locations::Address ? reinterpret_cast<std::uintptr_t>(pointer)
                                            : static_cast<std::uintptr_t>(pointer != nullptr));
    }
    void put(InterfaceRegisters service) {
        if (locations != Locations::Payload)
            put(locations == Locations::Address ? reinterpret_cast<std::uintptr_t>(service)
                                                : static_cast<std::uintptr_t>(service != nullptr));
    }
    void position(const SourceLocation& loc) {
        if (locations != Locations::Address && loc.file) {
            const auto [file, fresh] = files.try_emplace(loc.file, files.size() + 1);
            put(file->second);
            if (fresh) {
                if (fixed_anchors) valid = false;
                if (locations == Locations::PortableKey) put(loc.file->filename());
                key.source_files.push_back(loc.file);
            }
        } else {
            put(loc.file);
        }
        (*this)(loc.offset, loc.line, loc.column, loc.discriminator, loc.inline_origin);
    }
    void put(const SourceLocation& loc) {
        position(loc);
        if (locations == Locations::PortableKey && loc.file) position(written_location(loc));
    }
    void nominal(const NominalTypeKey& name, const void* identity, const void* arguments) {
        if (locations == Locations::PortableKey) {
            const auto ordinal = [&](const void* pointer) {
                return pointer ? identities.try_emplace(pointer, identities.size() + 1).first->second : 0;
            };
            (*this)(ordinal(identity), ordinal(arguments), name.canonical_name(TypeSpelling::Identity),
                    name.canonical_name(TypeSpelling::Mangling));
        } else {
            (*this)(identity, arguments);
        }
    }
    void put(const UInt128& value) { (*this)(value.low, value.high); }
    void put(const DataBaseOptions& base) {
        (*this)(base.name, base.base, base.sections, base.max_size, base.writable,
                base.readonly, base.literal, base.external);
    }
    void put(const sample::Key& line) { (*this)(line.offset, line.discriminator); }
    void put(const sample::Record& r) {
        (*this)(r.name, r.site, r.total, r.head, r.inlined, r.identity, r.checksum, r.lines.size());
        for (const auto& [line, count] : r.lines) (*this)(line, count);
        put(r.calls.size());
        for (const auto& [line, targets] : r.calls) {
            (*this)(line, targets.size());
            for (const auto& [target, count] : targets) (*this)(target, count);
        }
    }
    void put(const hir::Parameter& parameter) {
        const auto& [location, name, type, mode, physical_location, binding] = parameter;
        // Binding provenance belongs to AST lowering.
        (void)binding;
        (*this)(location, name, type, mode, physical_location);
    }
    void put(const hir::FunctionSignature& signature) {
        const auto& [result, parameters, abi, variadic, location, clobbers, stack] = signature;
        (*this)(result, parameters, abi, variadic, location, clobbers, stack);
    }
    void put(const hir::VariadicBinding& binding) {
        (*this)(binding.location, binding.name, binding.type, binding.state,
                binding.fields.size(), binding.record_bytes, binding.record_alignment);
        for (const auto& field : binding.fields) (*this)(field.state, field.type, field.offset);
    }
    void put(const hir::DefinedRecords& records) {
        put(records.element != nullptr);
        if (records.element) put(records.element->record);
        (*this)(records.count, records.stride);
    }
    void put(const WrittenKind& kind) { (*this)(kind.type_classes, kind.record, kind.bytes, kind.defined); }
    void put(const BorrowedRange& range) {
        (*this)(range.offset, range.size, range.store, range.definite);
    }
    void put(const FunctionEffects& effects) {
        (*this)(effects.known, effects.reads_inaccessible, effects.writes_inaccessible,
                effects.writes_other, effects.other_kinds, effects.other_objects,
                effects.writes_through, effects.captures, effects.reads_through,
                effects.read_objects, effects.private_reads, effects.private_writes,
                effects.memory_barrier);
    }
};

void layout_facts(KeyWriter& out, const hir::Module& hir) {
    out(hir.address_bits, hir.natural_alignment_limit, hir.vector_alignment_limit, hir.default_abi, hir.types.size());
    for (const auto& type : hir.types) {
        out.nominal(type.nominal_key(), type.nominal_identity.get(), type.nominal_arguments.get());
        out(type.kind, type.builtin, type.pointee, type.is_const, type.is_volatile, type.nominal_name,
            type.element, type.lanes, type.scalable, type.is_atomic, type.record, type.function,
            type.is_restrict, type.may_alias, type.address_space, type.byte_order, type.alignment);
    }
    out(hir.records.size());
    for (const auto& record : hir.records) {
        out(record.id, record.byte_order, record.is_union, record.complete, record.packed,
            record.explicit_alignment, record.alignment_complete, record.size,
            record.alignment, record.members.size());
        for (const auto& member : record.members)
            out(member.name, member.type, member.offset, member.alignment, member.bit_width,
                member.bit_offset, member.unit_bytes, member.packed, member.embedded);
        out(record.flexible.has_value());
        if (record.flexible) out(record.flexible->type, record.flexible->offset);
    }
}

void function_facts(KeyWriter& out, const hir::Function& f) {
    out(f.location, f.source_name, f.source_unit, f.unit_index, f.unit_ordinal, f.link_symbol,
        f.line_identity, f.linkage, f.result_type, f.parameters, f.result_location, f.abi, f.abi_contract,
        f.abi_explicit, f.address_taken, f.section, f.minimum_alignment, f.visibility, f.weak,
        f.mergeable, f.alias_target, f.weakref_target, f.fixed_address, f.temperature, f.used,
        f.retain, f.no_stack_protector, f.no_sanitize, f.clobbers, f.dynamic_registered_abi,
        f.dynamic_registers, f.dynamic_free, f.dynamic_save_if_written, f.dynamic_save_budget, f.dynamic_keep_full,
        f.dynamic_outputs, f.dynamic_unread, f.dynamic_promoted,
        f.variadic, f.variadic_bindings, f.naked, f.exception_behavior, f.ownership, f.labels);
    const auto declaration = [&](const FunctionDecl* decl) {
        out(decl != nullptr);
        if (!decl) return;
        out(decl->attributes.size());
        for (const auto& attr : decl->attributes) out(attr.name, attr.arguments);
    };
    declaration(f.definition);
    out(f.declarations.size());
    for (const auto* decl : f.declarations) declaration(decl);
}

void object_facts(KeyWriter& out, const hir::Object& o) {
    out(o.type, o.link_symbol, o.linkage, o.section, o.table_entry, o.minimum_alignment,
        o.visibility, o.weak, o.alias_target, o.weakref_target, o.fixed_address, o.is_thread_local,
        o.tls_model, o.literal, o.data_base, o.discarded, o.provides_storage, o.definition != nullptr,
        o.function_local_static());
}

void label_facts(KeyWriter& out, const hir::Label& l) {
    out(l.link_symbol, l.is_global, l.address_taken, l.definition != nullptr);
}

Key body_key(const ManagedFunction& body, std::size_t layout, std::size_t first,
             const FitCache::Passes& inputs, bool probe, bool portable) {
    KeyWriter out;
    if (portable) out.locations = KeyWriter::Locations::PortableKey;
    if (body.target_override) out(body.target_override->enabled_features());
    out(inputs.phase, first, layout, probe, inputs.cleanup, inputs.effects != nullptr, body);
    if (inputs.borrowers && body.source.value < inputs.borrowers->results.size())
        out(inputs.borrowers->results[body.source.value]);
    auto ids = std::exchange(out.key, {});
    out.key.bytes = std::move(ids.bytes);
    out.key.source_files = std::move(ids.source_files);
    const auto& hir = inputs.hir;
    out(ids.functions.size());
    for (const auto id : ids.functions) {
        function_facts(out, hir.function({id}));
        if (inputs.effects) {
            const bool present = id < inputs.effects->functions.size();
            out(present);
            if (present) out(inputs.effects->functions[id]);
            const auto* ranges = inputs.borrowers;
            const bool refined = ranges && id < ranges->functions.size() && !ranges->functions[id].empty();
            out(refined);
            if (refined) out(ranges->functions[id]);
        }
    }
    ids.labels.merge(out.key.labels);
    out(ids.labels.size());
    for (const auto id : ids.labels) label_facts(out, hir.labels.at(id));
    out(ids.objects.size());
    for (const auto id : ids.objects) {
        object_facts(out, hir.object(hir::ObjectId{id}));
        if (inputs.effects)
            out(static_cast<bool>(inputs.effects->named_objects.at(id)),
                static_cast<bool>(inputs.effects->private_objects.at(id)));
    }
    return {std::move(out.key.bytes), std::move(ids.functions),
            std::move(ids.objects), std::move(ids.labels), std::move(out.key.source_files)};
}

class BodyReader {
public:
    BodyReader(std::string_view bytes, std::span<const SourceFile* const> anchors = {})
        : bytes_(bytes), anchors_(anchors) {}

    template<class... T> void operator()(T&... fields) { (get(fields), ...); }

    std::uint64_t number() {
        std::uint64_t value = 0;
        for (unsigned shift = 0; shift < 64 && !bytes_.empty(); shift += 7) {
            const auto c = static_cast<unsigned char>(bytes_.front());
            bytes_.remove_prefix(1);
            if (shift == 63 && c > 1) break;
            value |= static_cast<std::uint64_t>(c & 127) << shift;
            if (c < 128) return value;
        }
        valid_ = false;
        return 0;
    }

    std::string_view text() {
        const auto size = number();
        if (size > bytes_.size()) {
            valid_ = false;
            return {};
        }
        const auto value = bytes_.substr(0, static_cast<std::size_t>(size));
        bytes_.remove_prefix(value.size());
        return value;
    }

    bool finished() const { return valid_ && bytes_.empty(); }

private:
    template<class T> requires std::is_enum_v<T>
    void get(T& field) {
        std::underlying_type_t<T> value{};
        get(value);
        field = static_cast<T>(value);
    }
    template<class T> requires std::is_integral_v<T>
    void get(T& field) {
        const auto value = number();
        field = static_cast<T>(value);
        if (static_cast<std::uint64_t>(field) != value) valid_ = false;
    }
    template<class T> requires requires (BodyReader& in, T& node) { mir_fields(in, node); }
    void get(T& node) { mir_fields(*this, node); }
    template<class T> requires requires (T id) { id.value; } &&
        (!requires (BodyReader& in, T& node) { mir_fields(in, node); })
    void get(T& id) { get(id.value); }
    template<class T> requires requires (T& t) { t.has_value(); }
    void get(T& field) {
        bool present{};
        get(present);
        if (present && valid_) {
            typename T::value_type value{};
            get(value);
            field = std::move(value);
        }
    }
    template<class T> void get(Rare<T>& field) {
        bool present{};
        get(present);
        if (present && valid_) get(field.edit());
    }
    template<class T, template<class...> class List>
        requires (std::is_same_v<List<T>, std::vector<T>> || std::is_same_v<List<T>, CompactVector<T>>)
    void get(List<T>& field) {
        const auto count = number();
        // Each entry occupies at least one byte in this format.
        if (count > bytes_.size() || count > remaining_storage_ / sizeof(T)) valid_ = false;
        if (!valid_) return;
        remaining_storage_ -= static_cast<std::size_t>(count) * sizeof(T);
        field.resize(static_cast<std::size_t>(count));
        for (std::size_t i = 0; valid_ && i < count; ++i) {
            T value{};
            get(value);
            field[i] = std::move(value);
        }
    }
    void get(std::string& field) { field = text(); }
    void get(SourceLocation& loc) {
        const auto ordinal = number();
        if (ordinal > anchors_.size()) valid_ = false;
        else if (ordinal) loc.file = anchors_[ordinal - 1];
        unsigned discriminator{};
        (*this)(loc.offset, loc.line, loc.column, discriminator, loc.inline_origin);
        loc.discriminator = discriminator & ~(1U << 31);
    }
    void get(InterfaceRegisters&) {}

    std::string_view bytes_;
    std::span<const SourceFile* const> anchors_;
    std::size_t remaining_storage_{128 * 1024 * 1024};
    bool valid_{true};
};

void disk_context(KeyWriter& out, const CompilerOptions& opt, const Subtarget& target,
                  const data::Module& data, const sample::Profile* profile) {
    out(opt.model_text, opt.target, target.target().architecture, target.object_format(), opt.profile, opt.cpu_facts, opt.fixed_registers, opt.reserved_registers,
        opt.file_prefix_maps, opt.data_bases, target.abi(), target.cpu(), target.tune(),
        target.enabled_features(), opt.floating_environment.traps, opt.floating_environment.behavior,
        opt.floating_environment.flush_denormal_results, opt.if_conversion_limit_explicit,
        opt.if_conversion_memory_limit_explicit);
    std::map<std::string, ResolvedOption> options(opt.resolved_options.begin(),
                                                  opt.resolved_options.end());
    options.erase("f.incremental-cache");
    options.erase("f.incremental-cache-size");
    options.erase("f.inline-group-growth");
    out(options.size());
    for (const auto& [name, setting] : options) {
        out(name, setting.origin, setting.value.index());
        std::visit([&](const auto& value) { out(value); }, setting.value);
    }
    out(data.address_bits, data.byte_order, data.objects.size());
    for (const auto& o : data.objects) {
        out(o.source, o.type, o.initializer, o.bits, o.address, o.bytes, o.size, o.read_only,
            o.invariant, o.relocations.size());
        for (const auto& reloc : o.relocations) out(reloc.offset, reloc.size, reloc.address);
    }
    out(profile != nullptr);
    if (profile) {
        out(profile->functions.size());
        for (const auto& [name, record] : profile->functions) out(name, record);
        out(profile->identified.size());
        for (const auto& [id, record] : profile->identified) out(id, record);
    }
}

} // namespace

struct FitCache::State {
    struct Result {
        std::string bytes;
        std::vector<const SourceFile*> files;
    };
    // Two independent hashes name a key, which can be larger than its result.
    using Identity = std::pair<std::uint64_t, std::uint64_t>;
    struct IdentityHash {
        std::size_t operator()(const Identity& id) const { return static_cast<std::size_t>(id.first); }
    };
    struct Shard {
        std::mutex mutex;
        std::unordered_map<Identity, Result, IdentityHash> entries;
    };
    std::array<Shard, 64> shards;
    incremental::DiskCache disk;
    incremental::DiskCache::Namespace directory;
    std::unordered_map<std::string, incremental::DiskCache::Namespace> disk_layouts;
    std::unordered_map<std::string, std::size_t> layouts;
    // Bound optimization state retained by the fitter.
    std::atomic<std::size_t> retained{};
    std::ofstream stats;
    std::uint64_t allowance{};
    bool probe{};
    bool last{};
    bool verify{};
    std::unordered_set<std::size_t> groups;

    std::size_t layout(const hir::Module& hir) {
        KeyWriter out;
        layout_facts(out, hir);
        return layouts.try_emplace(std::move(out.key.bytes), layouts.size()).first->second;
    }
};

FitCache::FitCache(const CompilerOptions& options, const Subtarget& target,
                   const ManagedModule& managed, const data::Module& data,
                   const std::shared_ptr<const sample::Profile>& profile)
    : state_(std::make_unique<State>()) {
    const auto directory = resolved_text(options, "f.incremental-cache");
    if (!directory.empty() && options.whole_program && !options.debug_info &&
        !options.group_sections && managed.probe_functions.empty() && (!profile || profile->probes.empty()) &&
        target.object_format() == ObjectFormat::Elf &&
        target.target().reusable_native_fit_results) {
        KeyWriter context;
        context(std::string_view("cross-mir-v6"));
        disk_context(context, options, target, data, profile.get());
        state_->disk = incremental::DiskCache(options);
        state_->directory = state_->disk.open(context.key.bytes);
    }
    if (const auto* path = std::getenv("CROSS_FIT_REUSE_STATS"))
        state_->stats.open(path, std::ios::app);
    const auto* verify = std::getenv("CROSS_VERIFY_INCREMENTAL_CACHE");
    state_->verify = verify && std::string_view(verify) == "1";
}

FitCache::~FitCache() = default;

void FitCache::trial(std::uint64_t allowance, bool probe, bool last) {
    state_->allowance = allowance;
    state_->probe = probe;
    state_->last = last;
}

FitCache::Observation::Observation(FitCache& cache, std::string_view phase,
                                    const ManagedModule& module, const hir::Module& hir) {
    if (!cache.state_->stats.is_open()) return;
    cache_ = &cache;
    phase_ = phase;
    KeyWriter out;
    out.locations = KeyWriter::Locations::PortableKey;
    out(phase_, cache.state_->probe, module.functions.size(), hir.functions.size(), hir.objects.size());
    layout_facts(out, hir);
    for (const auto& f : hir.functions) function_facts(out, f);
    for (const auto& o : hir.objects) object_facts(out, o);
    for (const auto& l : hir.labels) label_facts(out, l);
    for (const auto& f : module.functions) out(f);
    fingerprint_ = std::hash<std::string_view>{}(out.key.bytes);
    start_ = std::chrono::steady_clock::now();
}

FitCache::Observation::~Observation() {
    if (!cache_) return;
    auto& state = *cache_->state_;
    const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_);
    const bool repeated = !state.groups.insert(fingerprint_).second;
    state.stats << "group\t" << state.allowance << '\t' << state.probe << '\t' << phase_
                << '\t' << fingerprint_ << '\t' << repeated << '\t' << seconds.count() << '\n';
}

bool FitCache::run(const Passes& inputs, ManagedModule& module, unsigned jobs, bool serial,
                   std::size_t first, const std::function<bool(ManagedFunction&)>& run) {
    auto& state = *state_;
    const bool measure = state.stats.is_open();
    const bool cacheable = !serial && (inputs.phase == "scalar" || inputs.phase == "scalar-prefix" ||
                                       inputs.phase == "scalar-ranges");
    if (!cacheable && !measure) {
        std::atomic<bool> changed{};
        run_jobs(module.functions.size(), serial ? 1 : jobs, [&](std::size_t index) {
            if (run(module.functions[index])) changed.store(true, std::memory_order_relaxed);
        });
        return changed.load(std::memory_order_relaxed);
    }

    const auto start = std::chrono::steady_clock::now();
    auto layout = state.layout(inputs.hir);
    const auto stable_layout_key = [&] {
        KeyWriter out;
        out.locations = KeyWriter::Locations::PortableKey;
        layout_facts(out, inputs.hir);
        return std::move(out.key.bytes);
    };
    incremental::DiskCache::Namespace directory;
    std::size_t stable_layout{};
    if (measure || (cacheable && state.directory)) {
        auto stable = stable_layout_key();
        if (measure) stable_layout = std::hash<std::string_view>{}(stable);
        if (cacheable && state.directory) {
            auto [found, inserted] = state.disk_layouts.try_emplace(std::move(stable));
            if (inserted) found->second = state.disk.intern(state.directory, found->first);
            directory = found->second;
        }
    }
    std::atomic<std::size_t> hits{}, disk_hits{}, uncovered{}, writers{};
    std::atomic<std::uint64_t> miss_ns{};
    std::atomic<bool> changed{};
    std::vector<std::size_t> fingerprints(measure ? module.functions.size() : 0);
    run_jobs(module.functions.size(), serial ? 1 : jobs, [&](std::size_t index) {
        auto& body = module.functions[index];
        if (module.settled(body)) return;
        // Range seeds depend on the full group's call graph. Cached bodies
        // key only the local MIR and may have been computed by a fit probe.
        if (body.private_call_ranges) {
            if (run(body)) changed.store(true, std::memory_order_relaxed);
            return;
        }
        auto key = body_key(body, layout, first, inputs, state.probe, false);
        Key portable;
        if (measure || directory)
            portable = body_key(body, 0, first, inputs, state.probe, true);
        if (measure) fingerprints[index] = std::hash<std::string_view>{}(portable.bytes) ^
                                           stable_layout;

        const State::Identity identity{std::hash<std::string_view>{}(key.bytes), incremental::digest(key.bytes)};
        auto& shard = state.shards[identity.first % state.shards.size()];
        const State::Result* memory = nullptr;
        decltype(shard.entries)::node_type taken;
        if (cacheable) {
            std::lock_guard lock(shard.mutex);
            if (auto found = shard.entries.find(identity); found != shard.entries.end()) {
                memory = &found->second;
                if (state.last) taken = shard.entries.extract(found);
            }
        }
        std::optional<incremental::DiskCache::Record> record;
        std::optional<ManagedFunction> previous;
        bool previous_changed{};
        const auto decode = [&](std::string_view bytes, std::span<const SourceFile* const> files) {
            BodyReader reader(bytes, files);
            ManagedFunction candidate;
            reader(previous_changed, candidate);
            if (reader.finished() && candidate.source == body.source) {
                candidate.target_override = body.target_override;
                candidate.interface_registers = body.interface_registers;
                previous = std::move(candidate);
            }
        };
        if (memory) {
            decode(memory->bytes, memory->files);
            if (previous) ++hits;
        } else if (directory) {
            record = state.disk.read(directory, portable.bytes);
            if (record) {
                BodyReader reader(record->bytes);
                if (reader.text() == portable.bytes) {
                    const auto bytes = reader.text();
                    const auto check = reader.number();
                    if (reader.finished() && check == incremental::digest(bytes))
                        decode(bytes, portable.source_files);
                }
            }
            if (previous) {
                record->hit();
                ++disk_hits;
            }
        }

        const auto remember = [&](const std::string& bytes,
                                  const std::vector<const SourceFile*>& files) {
            const auto charge = bytes.size() + files.size() * sizeof(const SourceFile*);
            constexpr std::size_t limit = 384 * 1024 * 1024;
            if (state.last || state.retained.load(std::memory_order_relaxed) + charge > limit) return;
            // Keep the encoded record at its written size. KeyWriter's spare
            // capacity belongs to the current function job.
            State::Result stored{bytes, files};
            std::lock_guard lock(shard.mutex);
            if (shard.entries.try_emplace(identity, std::move(stored)).second)
                state.retained.fetch_add(charge, std::memory_order_relaxed);
        };
        const auto save = [&](bool result) {
            KeyWriter writer;
            writer.locations = KeyWriter::Locations::Payload;
            if (directory) writer.anchor(std::move(portable.source_files));
            writer(result, body);
            if (!writer.valid) {
                writer = {};
                writer.locations = KeyWriter::Locations::Payload;
                writer(result, body);
            } else if (directory && !previous) {
                KeyWriter file;
                file(portable.bytes, writer.key.bytes, incremental::digest(writer.key.bytes));
                state.disk.store(directory, portable.bytes, file.key.bytes);
            }
            remember(writer.key.bytes, writer.key.source_files);
        };
        if (previous && !state.verify) {
            body = std::move(*previous);
            if (previous_changed) changed.store(true, std::memory_order_relaxed);
            if (!memory) save(previous_changed);
            return;
        }

        const auto types = inputs.hir.types.size();
        hir::EntityReads reads{key.functions, key.objects, false, &key.labels};
        const auto before = measure ? std::chrono::steady_clock::now()
                                    : std::chrono::steady_clock::time_point{};
        const bool result = [&] {
            struct ReadScope {
                hir::EntityReads* outer;
                ~ReadScope() { hir::EntityReads::active = outer; }
            } scope{std::exchange(hir::EntityReads::active, &reads)};
            return run(body);
        }();
        if (measure && !previous)
            miss_ns += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - before).count());
        if (result) changed.store(true, std::memory_order_relaxed);
        const bool append = inputs.hir.types.size() != types;
        if (append) {
            ++writers;
            layout = state.layout(inputs.hir);
            if (measure) stable_layout = std::hash<std::string_view>{}(stable_layout_key());
        }
        if (reads.outside) ++uncovered;
        if (previous && (reads.outside || append || previous_changed != result || [&] {
                KeyWriter expected, actual;
                expected(*previous);
                actual(body);
                return expected.key.bytes != actual.key.bytes;
            }())) {
            throw FitCacheVerificationFailure{body.source};
        }
        if (cacheable && !memory && !reads.outside && !append) save(result);
    });
    if (measure) {
        const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
        state.stats << "passes\t" << state.allowance << '\t' << state.probe << '\t' << inputs.phase
                    << '\t' << inputs.cleanup << '\t' << first << '\t' << serial << '\t'
                    << module.functions.size() << '\t' << hits << '\t' << uncovered << '\t'
                    << writers << '\t' << seconds.count() << '\t' << disk_hits << '\t'
                    << static_cast<double>(miss_ns.load()) / 1e9 << '\n';
        for (std::size_t index = 0; index < fingerprints.size(); ++index)
            state.stats << "body\t" << module.functions[index].source.value << '\t'
                        << fingerprints[index] << '\n';
    }
    return changed.load(std::memory_order_relaxed);
}

} // namespace cross::mir
