// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/workers.hpp"
#include "middle/mir_profile.hpp"

#include "common/control_flow.hpp"
#include "common/sample_profile.hpp"
#include "common/source.hpp"
#include "common/uint128.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <filesystem>
#include <map>
#include <optional>
#include <tuple>

namespace cross::mir {

namespace {

class ProbeHash {
public:
    void add(std::uint64_t value) {
        for (unsigned byte = 0; byte < 8; ++byte) {
            add_byte(static_cast<unsigned char>(value));
            value >>= 8;
        }
    }

    void add(std::string_view text) {
        add(text.size());
        for (const char c : text) add_byte(static_cast<unsigned char>(c));
    }

    [[nodiscard]] std::uint64_t value() const { return hash_; }

private:
    void add_byte(unsigned char byte) { hash_ = (hash_ ^ byte) * 1099511628211ULL; }
    std::uint64_t hash_{14695981039346656037ULL};
};

} // namespace

void assign_sample_probes(ManagedModule& module, const hir::Module& hir_module,
                          const Subtarget& subtarget, const CompilerOptions& options) {
    std::error_code path_error;
    const auto cwd = std::filesystem::current_path(path_error);
    std::map<std::string, std::string, std::less<>> modules;
    const auto module_id = [&](const std::string& unit) -> const std::string& {
        auto [at, inserted] = modules.try_emplace(unit);
        if (inserted) {
            auto path = std::filesystem::path(unit).lexically_normal();
            if (path.is_absolute()) {
                const auto relative = path.lexically_relative(cwd);
                path = relative.empty() || *relative.begin() == ".." ? path.filename() : relative;
            }
            at->second = sample::escape_token(options.profile_sample_module.empty()
                ? path.generic_string() : options.profile_sample_module);
            if (!options.group.empty()) at->second += '@' + sample::escape_token(options.group);
        }
        return at->second;
    };
    const auto identity = [&](const auto& entity) {
        if (entity.linkage == Linkage::Global) return sample::escape_token(entity.link_symbol);
        return '@' + module_id(entity.source_unit) + '/' +
               sample::escape_token(sample::local_symbol(entity.link_symbol));
    };
    module.probe_functions.resize(hir_module.functions.size());
    module.probe_fingerprints.resize(hir_module.functions.size());
    for (const auto& function : hir_module.functions) {
        module.probe_functions[function.id.value] = {
            sample::escape_token(function.link_symbol), identity(function), 0, false};
    }

    // Dense numbers are local to this reachable graph, in entry-first
    // successor order, independent of debug locations and of other bodies.
    std::map<std::uint32_t, std::string> type_names;
    const auto type_name = [&](hir::TypeId id) -> const std::string& {
        auto [at, inserted] = type_names.try_emplace(id.value);
        if (inserted) at->second = hir::type_name(hir_module, id);
        return at->second;
    };
    for (auto& function : module.functions) {
        std::vector<BlockId> order;
        std::vector<std::uint32_t> block_numbers(function.blocks.size());
        const auto enqueue = [&](BlockId block) {
            if (block_numbers[block.value]) return;
            order.push_back(block);
            block_numbers[block.value] = static_cast<std::uint32_t>(order.size());
        };
        enqueue(function.entry);
        for (std::size_t index = 0; index < order.size(); ++index) {
            for (const auto successor : function.blocks[order[index].value].terminator.successors)
                enqueue(successor);
        }
        std::uint32_t next_probe = 0, next_value = 0, next_slot = 0;
        std::vector<std::uint32_t> value_numbers(function.values.size());
        std::vector<std::uint32_t> slot_numbers(function.slots.size());
        for (const auto id : order) {
            auto& block = function.blocks[id.value];
            block.probes = {{++next_probe, {}}};
            for (const auto value : block.values) {
                value_numbers[value.value] = ++next_value;
                auto& operation = function.values[value.value];
                if (operation.kind == ValueKind::Call) operation.call_probe = ++next_probe;
            }
        }
        const auto slot = [&](std::optional<SlotId> id) {
            if (!id) return 0U;
            auto& number = slot_numbers[id->value];
            if (!number) number = ++next_slot;
            return number;
        };
        ProbeHash cfg, body;
        cfg.add(sample::probe_version);
        body.add(sample::probe_version);
        body.add(type_name(function.result_type));
        cfg.add(order.size());
        for (const auto id : order) {
            const auto& block = function.blocks[id.value];
            const auto& terminator = block.terminator;
            cfg.add(block.probes.front().id);
            cfg.add(static_cast<unsigned>(terminator.kind));
            cfg.add(terminator.successors.size());
            for (const auto successor : terminator.successors)
                cfg.add(block_numbers[successor.value]);
            body.add(terminator.value ? value_numbers[terminator.value->value] : 0);
            body.add(terminator.in_memory);
            body.add(terminator.memory_alignment);
            body.add(block.values.size());
            for (const auto value : block.values) {
                const auto& op = function.values[value.value];
                if (op.call_probe) {
                    cfg.add(op.call_probe);
                    cfg.add(op.callee ? module.probe_functions[op.callee->value].identity
                                      : op.call_signature ? type_name(*op.call_signature) : "");
                }
                body.add(static_cast<unsigned>(op.kind));
                body.add(type_name(op.type));
                body.add(static_cast<unsigned>(op.unary));
                body.add(static_cast<unsigned>(op.binary));
                body.add(static_cast<unsigned>(op.cast));
                body.add(static_cast<unsigned>(op.intrinsic));
                body.add(static_cast<unsigned>(op.atomic));
                body.add(static_cast<unsigned>(op.memory_order));
                body.add(static_cast<unsigned>(op.failure_order));
                body.add(op.integer);
                body.add(op.integer_high);
                body.add(op.parameter_index);
                body.add(slot(op.slot));
                body.add(op.is_volatile_access);
                body.add(op.must_tail);
                // Stronger alignment inferred from a containing object
                // does not change the profiled access.
                auto alignment = op.memory_alignment;
                if (alignment > 1 && (op.kind == ValueKind::PointerLoad || op.kind == ValueKind::PointerStore)) {
                    const auto type = op.kind == ValueKind::PointerLoad ? op.type
                        : function.values[op.operands[1].value].type;
                    const auto natural = hir::layout_alignment(hir_module, type, subtarget.target());
                    alignment = std::min(alignment, static_cast<unsigned>(natural.value_or(1)));
                }
                body.add(alignment);
                body.add(op.bit_field_region ? op.bit_field_region->width : 0);
                body.add(op.bit_field_region ? op.bit_field_region->offset : 0);
                body.add(op.callee ? module.probe_functions[op.callee->value].identity : "");
                body.add(op.object ? identity(hir_module.object(*op.object)) : "");
                body.add(op.label ? hir_module.labels[op.label->value].source_name : "");
                if (op.kind == ValueKind::MachineInstruction)
                    body.add(instruction_form(subtarget.target(), op.instruction_form).name);
                body.add(op.operands.size());
                for (const auto operand : op.operands)
                    body.add(value_numbers[operand.value]);
                body.add(op.call_arguments.size());
                for (const auto& argument : op.call_arguments) {
                    body.add(type_name(argument.type));
                    body.add(argument.value ? value_numbers[argument.value->value] : 0);
                    body.add(slot(argument.cell));
                    body.add(argument.unnamed);
                }
                body.add(op.incoming.size());
                for (const auto& incoming : op.incoming) {
                    body.add(block_numbers[incoming.predecessor.value]);
                    body.add(value_numbers[incoming.value.value]);
                }
            }
            cfg.add(0); // End of the block's ordered call probes.
        }
        // What each block does by itself: its operations with the operands
        // that it computes, without numbers that depend on other blocks.
        auto& fingerprints = module.probe_fingerprints[function.source.value];
        fingerprints.resize(next_probe);
        for (const auto id : order) {
            const auto& block = function.blocks[id.value];
            ProbeHash hash;
            std::unordered_map<std::uint32_t, std::uint32_t> numbers;
            for (const auto value : block.values) {
                const auto& op = function.values[value.value];
                numbers.emplace(value.value, static_cast<std::uint32_t>(numbers.size() + 1));
                hash.add(static_cast<unsigned>(op.kind));
                hash.add(type_name(op.type));
                hash.add(static_cast<unsigned>(op.unary));
                hash.add(static_cast<unsigned>(op.binary));
                hash.add(static_cast<unsigned>(op.cast));
                hash.add(static_cast<unsigned>(op.intrinsic));
                hash.add(static_cast<unsigned>(op.atomic));
                hash.add(op.integer);
                hash.add(op.integer_high);
                hash.add(op.parameter_index);
                hash.add(op.is_volatile_access);
                hash.add(op.callee ? module.probe_functions[op.callee->value].identity : "");
                hash.add(op.object ? identity(hir_module.object(*op.object)) : "");
                for (const auto operand : op.operands) {
                    const auto own = numbers.find(operand.value);
                    hash.add(own == numbers.end() ? 0 : own->second);
                }
                if (op.call_probe)
                    fingerprints[op.call_probe - 1] = sample::call_fingerprint(
                        op.callee ? module.probe_functions[op.callee->value].identity : "");
            }
            hash.add(static_cast<unsigned>(block.terminator.kind));
            hash.add(block.terminator.successors.size());
            const auto own = static_cast<std::uint32_t>(hash.value() ^ hash.value() >> 32);
            fingerprints[block.probes.front().id - 1] = own ? own : 1;
        }
        body.add(cfg.value());
        auto& descriptor = module.probe_functions[function.source.value];
        descriptor.checksum = body.value();
        descriptor.defined = true;
    }
}

void match_stale_probes(ManagedModule& module) {
    const auto* profile = module.sample_profile.get();
    if (!profile || profile->probes.empty()) return;
    std::vector<sample::ProbeShape> functions;
    functions.reserve(module.functions.size());
    sample::ProbeShapes shapes;
    for (const auto& function : module.functions) {
        auto& shape = functions.emplace_back(module.probe_functions[function.source.value]);
        for (const auto fingerprint : module.probe_fingerprints[function.source.value])
            shape.probes.push_back({fingerprint, false});
        for (const auto& block : function.blocks) for (const auto id : block.values)
            if (const auto call = function.values[id.value].call_probe) shape.probes[call - 1].call = true;
        shapes.emplace(shape.function.identity, &shape);
    }
    const auto stale = [&](auto&& self, const sample::Record& record) -> bool {
        const auto shape = shapes.find(record.identity);
        return shape != shapes.end() && (record.checksum != shape->second->function.checksum ||
               std::ranges::any_of(record.inlined, [&](const auto& child) { return self(self, child); }));
    };
    std::shared_ptr<sample::Profile> matched;
    for (const auto& shape : functions) {
        const auto* record = profile->find_probe(shape.function);
        if (!record) record = profile->stale_probe(shape.function);
        if (!record || record->fingerprints.empty() || !stale(stale, *record)) continue;
        auto current = sample::match_probes(*record, shape, shapes);
        if (!current) continue;
        if (!matched) matched = std::make_shared<sample::Profile>(*profile);
        matched->probes.at(shape.function.identity).insert_or_assign(shape.function.checksum, std::move(*current));
    }
    if (matched) module.sample_profile = std::move(matched);
}

const sample::Record* sample_record(const ManagedModule& module, const ManagedFunction& function,
                                    const hir::Module& hir_module) {
    const auto* profile = module.sample_profile.get();
    if (!profile) return nullptr;
    if (profile->probes.empty()) {
        const auto& entity = hir_module.function(function.source);
        return profile->find(entity.link_symbol, entity.line_identity);
    }
    if (function.source.value >= module.probe_functions.size()) return nullptr;
    return profile->find_probe(module.probe_functions[function.source.value]);
}

namespace {

auto probe_descriptors(const ManagedModule& module) {
    std::map<std::string_view, const sample::ProbeFunction*, std::less<>> available;
    for (const auto& descriptor : module.probe_functions)
        if (descriptor.defined) available.emplace(descriptor.identity, &descriptor);
    return available;
}

} // namespace

void validate_sample_probes(const ManagedModule& module, Diagnostics& diagnostics, bool verbose) {
    const auto* profile = module.sample_profile.get();
    if (!profile || profile->probes.empty()) return;
    const auto available = probe_descriptors(module);
    unsigned matched = 0, stale = 0, inline_matched = 0, inline_stale = 0;
    const auto note = [&](const std::string& message) {
        if (diagnostics.enabled(Warning::ProfileMismatch))
            diagnostics.command_note("stale sample probe record for " + message + " [-Wprofile-mismatch]");
    };
    const auto check = [&](auto&& self, const sample::Record& record, const std::string& path) -> void {
        for (const auto& child : record.inlined) {
            const auto found = available.find(child.identity);
            if (found == available.end()) continue;
            const auto frame = path + " / " + std::to_string(child.site.offset) + " " + child.identity;
            if (child.checksum == found->second->checksum) {
                ++inline_matched;
                self(self, child, frame);
            } else if (!record.inline_probe(child.site.offset, *found->second)) {
                ++inline_stale;
                note(frame + " (expected checksum " + std::to_string(found->second->checksum) + ", got " +
                     std::to_string(child.checksum) + ")");
            }
        }
    };
    for (const auto& [identity, descriptor] : available) {
        if (const auto* record = profile->find_probe(*descriptor)) {
            ++matched;
            check(check, *record, std::string(identity));
        } else if (profile->probes.contains(identity)) {
            ++stale;
            note(std::string(identity) + " (expected checksum " + std::to_string(descriptor->checksum) + ")");
        }
    }
    if (verbose) {
        diagnostics.command_note("sample probes: " + std::to_string(matched) + " matched roots, " +
            std::to_string(stale) + " stale roots, " + std::to_string(inline_matched) +
            " matched inline records, " + std::to_string(inline_stale) + " stale inline records");
    }
}

namespace {

// A file that several units include is loaded for each of them.
bool same_file(SourceLocation left, SourceLocation right) {
    return left.file == right.file || (left.file && right.file && left.file->filename() == right.file->filename());
}

} // namespace

void prepare_sample_lines(ManagedModule& module, hir::Module& hir_module,
                          const CompilerOptions& options, Diagnostics& diagnostics) {
    const auto* profile = module.sample_profile.get();
    if (!profile || !profile->probes.empty()) return;
    // HIR saved the token before numbering. DWARF uses the final linkage
    // and the written location of the definition, including in headers.
    for (auto& function : hir_module.functions) {
        if (function.linkage == Linkage::Global) continue;
        const auto place = written_location(function.location);
        if (!place.valid()) {
            function.line_identity.clear();
            continue;
        }
        const std::filesystem::path file(mapped_source_path(options, *place.file));
        function.line_identity = '@' + sample::escape_token(file.lexically_normal().generic_string()) +
                                 '/' + function.line_identity;
    }

    std::map<std::string_view, sample::BodyLines> bodies;
    std::map<std::string_view, std::vector<const sample::BodyLines*>> by_id;
    for (const auto& function : module.functions) {
        const auto& entity = hir_module.function(function.source);
        if (!entity.definition || !entity.definition->body) continue;
        const auto first = written_location(entity.location);
        const auto last = written_location(entity.definition->body->scope_end);
        if (!first.valid() || !last.valid() || !first.line || last.line < first.line ||
            !same_file(first, last)) continue;
        auto& body = bodies[entity.link_symbol];
        if (!entity.line_identity.empty()) by_id[entity.line_identity].push_back(&body);
        body.end = last.line - first.line;
        const auto add = [&](SourceLocation location, std::optional<hir::FunctionId> callee = {}) {
            const auto place = written_location(location);
            if (!place.valid() || place.line < first.line || !same_file(place, first)) return;
            const auto offset = place.line - first.line;
            if (offset) body.code.insert(offset);
            if (callee) {
                const auto& target = hir_module.function(*callee);
                body.calls.emplace(offset, target.link_symbol);
                if (!target.line_identity.empty()) body.call_ids.emplace(offset, target.line_identity);
            }
        };
        for (const auto& block : function.blocks) {
            for (const auto id : block.values) {
                const auto& value = function.values[id.value];
                // Lifetime markers can give the opening brace or an
                // uninitialized declaration a spurious code offset.
                if (value.kind == ValueKind::LifetimeStart || value.kind == ValueKind::LifetimeEnd ||
                    value.kind == ValueKind::VoidValue) continue;
                add(value.location, value.kind == ValueKind::Call ? value.callee : std::nullopt);
            }
            add(block.terminator.location);
        }
    }

    // Groups share the input. Filter before inlining, working-set cutoffs
    // and size trials, leaving records for other groups alone.
    std::set<std::string> reported;
    const auto stale = [&](const sample::Record& record) {
        if (record.identity.empty()) {
            const auto body = bodies.find(record.name);
            if (body == bodies.end() || !body->second.stale(record)) return false;
        } else {
            // A shared header record can be confirmed by any copy of the definition.
            const auto copies = by_id.find(record.identity);
            if (copies == by_id.end() || std::ranges::any_of(copies->second,
                [&](const auto* body) { return !body->stale(record); })) return false;
        }
        const auto& key = record.identity.empty() ? record.name : record.identity;
        if (diagnostics.enabled(Warning::ProfileMismatch) && reported.insert(key).second)
            diagnostics.command_note("stale sample record for " + key +
                                     " ignored [-Wprofile-mismatch]");
        return true;
    };
    const auto contains_stale = [&](auto&& self, const sample::Record& record) -> bool {
        return stale(record) || std::ranges::any_of(record.inlined,
            [&](const auto& child) { return self(self, child); });
    };
    const auto stale_tree = [&](const auto& item) { return contains_stale(contains_stale, item.second); };
    if (std::ranges::none_of(profile->functions, stale_tree) &&
        std::ranges::none_of(profile->identified, stale_tree)) return;

    auto filtered = std::make_shared<sample::Profile>(*profile);
    const auto filter = [&](auto&& self, sample::Record& record) -> void {
        std::erase_if(record.inlined, [&](const sample::Record& child) {
            if (!stale(child)) return false;
            // Keep the parent's evidence of a call, without the body.
            record.lines.try_emplace(child.site, child.entries());
            return true;
        });
        for (auto& child : record.inlined) self(self, child);
    };
    for (auto* roots : {&filtered->functions, &filtered->identified}) {
        for (auto it = roots->begin(); it != roots->end();) {
            if (stale(it->second)) it = roots->erase(it);
            else {
                filter(filter, it->second);
                ++it;
            }
        }
    }
    module.sample_profile = std::move(filtered);
}

std::uint64_t sample_working_set_count(const ManagedModule& module, unsigned permille) {
    if (!module.sample_profile || !permille) return 0;
    const auto& profile = *module.sample_profile;
    if (profile.probes.empty()) return profile.working_set_count(permille);
    if (const auto threshold = profile.probe_working_set.find(permille);
        threshold != profile.probe_working_set.end()) return threshold->second;
    const auto available = probe_descriptors(module);
    std::vector<std::uint64_t> counts;
    const auto collect = [&](auto&& self, const sample::Record& record) -> void {
        for (const auto& [key, count] : record.lines) counts.push_back(count);
        for (const auto& child : record.inlined) {
            const auto found = available.find(child.identity);
            if (found != available.end()) {
                if (child.checksum == found->second->checksum) self(self, child);
            } else if (std::ranges::count_if(record.inlined, [&](const sample::Record& sibling) {
                           return sibling.site == child.site && sibling.identity == child.identity;
                       }) == 1) {
                self(self, child);
            }
        }
    };
    for (const auto& [identity, variants] : profile.probes) {
        if (const auto found = available.find(identity); found != available.end()) {
            if (const auto* record = profile.find_probe(*found->second)) collect(collect, *record);
        } else if (variants.size() == 1) {
            collect(collect, variants.begin()->second);
        }
    }
    return sample::working_set_count(std::move(counts), permille);
}

template <class Function, class Set>
static void number_lines(Function& function, Set set) {
    // An inlined call (plus one, zero outside any), a written file, and
    // a line.
    using Line = std::tuple<std::uint32_t, std::uintptr_t, unsigned>;
    std::map<Line, unsigned> next;
    // Code placed at the function's own location, such as its prologue,
    // keeps the declaration line's discriminator zero.
    if (const auto declared = written_location(function.location); declared.valid()) {
        next[Line{0, reinterpret_cast<std::uintptr_t>(declared.file), declared.line}] = 1;
    }
    for (auto& block : function.blocks) {
        std::map<Line, unsigned> here;
        const auto assign = [&](auto& location, std::optional<InlineSiteId> site, std::size_t index) {
            if (!location.valid()) return;
            const auto written = written_location(location);
            if (!written.valid()) return;
            const Line line{site ? site->value + 1 : 0,
                            reinterpret_cast<std::uintptr_t>(written.file), written.line};
            const auto [found, inserted] = here.try_emplace(line, 0U);
            if (inserted) found->second = next[line]++;
            set(location, index, found->second);
        };
        for (const auto id : block.values) {
            auto& value = function.values[id.value];
            assign(value.location, value.inline_site, id.value);
        }
        assign(block.terminator.location, block.terminator.inline_site,
               function.values.size() + block.id.value);
    }
}

void assign_discriminators(ManagedFunction& function) {
    number_lines(function, [](SourceLocation& location, std::size_t, unsigned discriminator) {
        location.discriminator = discriminator & ~(1U << 31);
    });
}

void assign_discriminators(ManagedModule& module, unsigned jobs) {
    run_jobs(module.functions.size(), jobs, [&](std::size_t index) {
        assign_discriminators(module.functions[index]);
    });
}

namespace {

// A line relative to the declaration of the function it is written in.
// Code written before that line, which a profile gives offset zero with
// the declaration's own code, reads no count, nor does code of another file.
std::optional<sample::Key> profile_key(SourceLocation location, SourceLocation declaration) {
    const auto written = written_location(location);
    if (!written.valid() || written.line == 0 || written.line < declaration.line ||
        !same_file(written, declaration)) return std::nullopt;
    return sample::Key{written.line - declaration.line, location.discriminator};
}

// The record that counts the code of the function or of one of its
// inlined calls, where its function is declared, and the share of
// the record's counts that belongs to this code: all of them, or, for the
// callee's own record read for a call that the profiled program did not
// inline, the call's count over the callee's entries.
struct Scope {
    const sample::Record* record{};
    SourceLocation declaration{};
    std::uint64_t calls{1};
    std::uint64_t entries{1};

    [[nodiscard]] std::uint64_t scaled(std::uint64_t count) const {
        if (calls == entries) return count;
        const auto [share, rest] = divide(multiply(UInt128{count}, UInt128{calls}),
                                          UInt128{entries});
        return share.high ? UINT64_MAX : share.low;
    }
};

// The scopes of the code of `function` by inlined call, resolved once.
class Scopes {
public:
    Scopes(const ManagedModule& module, const ManagedFunction& function,
           const hir::Module& hir_module, bool recover_inline_lines = false,
           std::span<const unsigned> lines = {})
        : module_(module), function_(function), hir_module_(hir_module),
          record_(sample_record(module, function, hir_module)),
          memo_(function.inline_sites.size()), recover_inline_lines_(recover_inline_lines), lines_(lines) {}

    SourceLocation sample_location(SourceLocation written, std::size_t index) const {
        if (!lines_.empty()) written.discriminator = lines_[index];
        return written;
    }

    [[nodiscard]] bool recorded() const { return record_ != nullptr; }
    [[nodiscard]] const sample::Record& root() const { return *record_; }

    std::optional<Scope> operator()(std::optional<InlineSiteId> site) {
        if (!record_) return std::nullopt;
        if (!site) return Scope{record_, declared(function_.source)};
        if (site->value >= memo_.size()) return std::nullopt;
        if (!memo_[site->value])
            memo_[site->value] = resolve(function_.inline_sites[site->value]);
        return *memo_[site->value];
    }

    // Missing records do not measure zero executions. Nested frames
    // without a recorded parent inherit the same uncertainty.
    bool entered_without_record(InlineSiteId site) {
        while (site.value < function_.inline_sites.size()) {
            const auto& call = function_.inline_sites[site.value];
            if (const auto parent = (*this)(call.parent)) {
                const auto at = profile_key(call.location, parent->declaration);
                if (!at) return false;
                const auto& callee = hir_module_.function(call.callee);
                return parent->scaled(parent->record->calls_on(
                    at->offset, callee.link_symbol, callee.line_identity)) != 0;
            }
            if (!call.parent) break;
            site = *call.parent;
        }
        return false;
    }

private:
    [[nodiscard]] SourceLocation declared(hir::FunctionId id) const {
        return written_location(hir_module_.function(id).location);
    }

    // Only recover an adjacent record whose callee and discriminator agree
    // and whose site has no competing caller within the same window.
    const sample::Record* adjacent_inline(const Scope& parent, const InlineSite& call,
                                          sample::Key at, const hir::Function& callee) const {
        const auto nearby = [](sample::Key a, sample::Key b) {
            const auto [lo, hi] = std::minmax(a.offset, b.offset);
            return hi - lo <= 1 && a.discriminator == b.discriminator;
        };
        const sample::Record* match = nullptr;
        for (const auto& child : parent.record->inlined) {
            if (!child.matches(callee.link_symbol, callee.line_identity) || !nearby(at, child.site)) continue;
            if (match) return nullptr;
            match = &child;
        }
        if (!match) return nullptr;
        const auto competes = [&](SourceLocation location) {
            const auto key = profile_key(location, parent.declaration);
            return key && nearby(*key, match->site);
        };
        for (const auto& other : function_.inline_sites) {
            if (&other != &call && other.parent == call.parent && other.callee == call.callee &&
                competes(other.location)) return nullptr;
        }
        for (const auto& block : function_.blocks) {
            for (const auto id : block.values) {
                const auto& value = function_.values[id.value];
                if (value.kind == ValueKind::Call && value.callee == call.callee &&
                    value.inline_site == call.parent && competes(sample_location(value.location, id.value))) return nullptr;
            }
        }
        return match;
    }

    std::optional<Scope> resolve(const InlineSite& call) {
        const auto parent = (*this)(call.parent);
        if (!parent) return std::nullopt;
        if (!module_.sample_profile->probes.empty()) {
            if (!call.call_probe || call.callee.value >= module_.probe_functions.size()) return std::nullopt;
            const auto& callee = module_.probe_functions[call.callee.value];
            if (const auto* inlined = parent->record->inline_probe(call.call_probe, callee))
                return Scope{inlined, {}, parent->calls, parent->entries};
            const auto* own = module_.sample_profile->find_probe(callee);
            const auto calls = parent->record->probe_call(call.call_probe, callee);
            if (!own || own->head == 0 || !calls) return std::nullopt;
            return Scope{own, {}, parent->scaled(*calls), own->head};
        }
        const auto at = profile_key(call.location, parent->declaration);
        if (!at) return std::nullopt;
        const auto& callee = hir_module_.function(call.callee);
        if (const auto* inlined = parent->record->inlined_at(*at, callee.link_symbol, callee.line_identity))
            return Scope{inlined, declared(call.callee), parent->calls, parent->entries};
        if (recover_inline_lines_) {
            if (const auto* inlined = adjacent_inline(*parent, call, *at, callee))
                return Scope{inlined, declared(call.callee), parent->calls, parent->entries};
            return std::nullopt;
        }
        // The profiled program called the callee here: its own record
        // counts all of its calls, and this one takes its share.
        const auto* own = module_.sample_profile->find(callee.link_symbol, callee.line_identity);
        if (!own || own->entries() == 0) return std::nullopt;
        const auto calls = parent->record->calls_on(at->offset, callee.link_symbol, callee.line_identity);
        return Scope{own, declared(call.callee), parent->scaled(calls), own->entries()};
    }

    const ManagedModule& module_;
    const ManagedFunction& function_;
    const hir::Module& hir_module_;
    const sample::Record* record_;
    std::vector<std::optional<std::optional<Scope>>> memo_;
    bool recover_inline_lines_{};
    std::span<const unsigned> lines_;
};

// A line shared by both paths can give one arm the whole diamond's count.
// Recover its share when both ends corroborate that count and the other
// arm has an independent, smaller count. Without a sample on that arm,
// a residual within the same tolerance counts as zero.
void reconcile_diamond_counts(const ManagedFunction& function, const std::vector<bool>& unprofiled,
                              std::vector<std::optional<std::uint64_t>>& known) {
    const auto agrees = [](std::uint64_t a, std::uint64_t b) {
        const auto [lo, hi] = std::minmax(a, b);
        return hi - lo <= hi / 1000;
    };
    for (const auto& block : function.blocks) {
        const auto& next = block.terminator.successors;
        if (next.size() != 2 || next[0] == next[1] || !known[block.id.value]) continue;
        const auto& left = function.blocks[next[0].value];
        const auto& right = function.blocks[next[1].value];
        const auto& join = left.terminator.successors;
        if (left.predecessors.size() != 1 || right.predecessors.size() != 1 ||
            join.size() != 1 || join.front() == block.id || right.terminator.successors != join ||
            function.blocks[join.front().value].predecessors.size() != 2) continue;
        const auto& end = known[join.front().value];
        auto& a = known[left.id.value];
        auto& b = known[right.id.value];
        if (!end) continue;
        const auto total = *known[block.id.value];
        const bool whole_a = a && agrees(*a, total) && agrees(*a, *end);
        const bool whole_b = b && agrees(*b, total) && agrees(*b, *end);
        if (whole_a == whole_b) continue;
        auto& inclusive = whole_a ? *a : *b;
        auto& other = whole_a ? b : a;
        if (!other) {
            const auto missing = whole_a ? right.id : left.id;
            if (unprofiled.empty() || !unprofiled[missing.value]) other = 0;
        } else if (*other && *other < std::min(total, *end)) {
            inclusive = std::min(inclusive, total - *other);
        }
    }
}

} // namespace

std::optional<std::uint64_t> sampled_call_count(const ManagedModule& module,
                                                const ManagedFunction& function,
                                                const ManagedValue& call,
                                                const hir::Module& hir_module) {
    if (!module.sample_profile || !call.callee) return std::nullopt;
    Scopes scopes(module, function, hir_module);
    const auto code = scopes(call.inline_site);
    if (!code) return std::nullopt;
    if (!module.sample_profile->probes.empty()) {
        if (call.callee->value >= module.probe_functions.size()) return std::nullopt;
        const auto count = code->record->probe_call(call.call_probe, module.probe_functions[call.callee->value]);
        return count ? std::optional(code->scaled(*count)) : std::nullopt;
    }
    const auto at = profile_key(call.location, code->declaration);
    if (!at) return std::nullopt;
    const auto& callee = hir_module.function(*call.callee);
    return code->scaled(code->record->calls_on(at->offset, callee.link_symbol, callee.line_identity));
}

const sample::Record* sampled_record(const ManagedModule& module, hir::FunctionId function,
                                     const hir::Module& hir_module) {
    const auto* profile = module.sample_profile.get();
    if (!profile) return nullptr;
    if (!profile->probes.empty()) {
        if (function.value >= module.probe_functions.size()) return nullptr;
        return profile->find_probe(module.probe_functions[function.value]);
    }
    const auto& entity = hir_module.function(function);
    return profile->find(entity.link_symbol, entity.line_identity);
}

SampledTargets::SampledTargets(const ManagedModule& module, const hir::Module& hir_module)
    : module_(module), hir_module_(hir_module) {
    if (!module.sample_profile) return;
    const bool probes = !module.sample_profile->probes.empty();
    for (const auto& function : module.functions) {
        const auto id = function.source;
        if (probes && id.value < module.probe_functions.size())
            functions_.emplace(module.probe_functions[id.value].identity, id);
        else if (!probes)
            functions_.emplace(hir_module.function(id).link_symbol, id);
    }
}

std::optional<SampledTarget> SampledTargets::operator()(const ManagedFunction& function,
                                                        const ManagedValue& call) const {
    if (functions_.empty() || call.callee) return std::nullopt;
    Scopes scopes(module_, function, hir_module_);
    const auto code = scopes(call.inline_site);
    if (!code) return std::nullopt;
    const bool probes = !module_.sample_profile->probes.empty();
    const auto at = probes ? call.call_probe ? std::optional(sample::Key{call.call_probe, 0}) : std::nullopt
                           : profile_key(call.location, code->declaration);
    if (!at) return std::nullopt;
    // A profile of a program that had inlined a target there counts it in
    // the record of that inlined call.
    const auto& record = *code->record;
    std::map<std::string_view, std::uint64_t> targets;
    if (const auto found = record.calls.find(*at); found != record.calls.end())
        for (const auto& [name, count] : found->second) targets[name] += count;
    auto total = record.count(*at).value_or(0);
    for (const auto& child : record.inlined) {
        if (child.site != *at) continue;
        const auto entries = probes ? child.count({1, 0}).value_or(0) : child.entries();
        targets[probes ? std::string_view(child.identity) : std::string_view(child.name)] += entries;
        if (probes) total += entries;
    }
    std::optional<SampledTarget> most;
    for (const auto& [name, count] : targets) {
        total = std::max(total, count);
        const auto found = functions_.find(name);
        if (found != functions_.end() && count > (most ? most->count : 0)) most = {found->second, count, 0};
    }
    if (!most) return std::nullopt;
    most->count = code->scaled(most->count);
    most->total = code->scaled(total);
    return most;
}

namespace {

// Visits the places whose samples may count BLOCK. A phi stands where a
// variable is declared or was assigned, and a jump at the statement that it
// leaves, which says nothing about the block.
template <typename Visit>
void each_sampled_place(const ManagedFunction& function, const Scopes& scope, std::size_t block, Visit visit) {
    for (const auto id : function.blocks[block].values) {
        const auto& op = function.values[id.value];
        if (op.kind == ValueKind::Phi) continue;
        visit(scope.sample_location(op.location, id.value), op.inline_site,
              op.kind == ValueKind::Call ? &op : nullptr);
    }
    const auto& end = function.blocks[block].terminator;
    if (end.kind != TerminatorKind::Branch)
        visit(scope.sample_location(end.location, function.values.size() + block), end.inline_site, nullptr);
}

// Code that left a loop keeps its line, whose samples count the passes of
// the loop: they say nothing about a block outside.
class LoopLines {
public:
    LoopLines(const ManagedFunction& function, Scopes& scope) : scope_(scope), depth_(function.blocks.size()) {
        const auto count = function.blocks.size();
        const auto successors = [&](std::uint32_t block) -> const auto& {
            return function.blocks[block].terminator.successors;
        };
        const auto predecessors = [&](std::uint32_t block) -> const auto& {
            return function.blocks[block].predecessors;
        };
        const Dominance dominance(count, function.entry.value, successors, predecessors);
        for (const auto& loop : natural_loops(count, successors, predecessors, dominance))
            for (std::size_t block = 0; block < count; ++block) depth_[block] += loop.members[block];
        if (std::ranges::max(depth_) == 0) return;
        for (std::size_t block = 0; block < count; ++block)
            each_sampled_place(function, scope, block, [&](const auto& location, auto site, auto) {
                if (const auto at = place(location, site)) {
                    auto& most = deepest_[*at];
                    most = std::max(most, depth_[block]);
                }
            });
    }

    [[nodiscard]] bool outside(std::size_t block, SourceLocation location, std::optional<InlineSiteId> site) {
        if (deepest_.empty()) return false;
        const auto at = place(location, site);
        return at && deepest_.at(*at) > depth_[block];
    }

private:
    using Place = std::pair<std::uint32_t, sample::Key>;

    std::optional<Place> place(SourceLocation location, std::optional<InlineSiteId> site) {
        const auto code = scope_(site);
        const auto at = code ? profile_key(location, code->declaration) : std::nullopt;
        if (!at) return std::nullopt;
        return Place{site ? site->value + 1 : 0, *at};
    }

    Scopes& scope_;
    std::vector<unsigned> depth_;
    std::map<Place, unsigned> deepest_;
};

} // namespace

std::vector<sample::BlockCount> sample_block_counts(const ManagedModule& module,
                                               const ManagedFunction& function,
                                               const hir::Module& hir_module,
                                               bool renumber) {
    if (!module.sample_profile) return {};
    if (const auto it = module.merged_counts.find(function.source.value);
        it != module.merged_counts.end() && it->second.size() == function.blocks.size())
        return it->second;
    const auto count = function.blocks.size();
    for (std::size_t block = 0; block < count; ++block) {
        if (function.blocks[block].id.value != block) return {};
    }
    // A trial needs its own path discriminators, but all other fields
    // stay the same. Probe profiles do not use line numbers at all.
    std::vector<unsigned> lines;
    if (renumber && module.sample_profile->probes.empty()) {
        lines.resize(function.values.size() + function.blocks.size());
        number_lines(function, [&](const SourceLocation&, std::size_t index, unsigned discriminator) {
            lines[index] = discriminator;
        });
    }
    Scopes scope(module, function, hir_module, false, lines);
    if (!scope.recorded()) return {};
    std::vector<std::optional<std::uint64_t>> known(count);
    std::vector<std::uint64_t> partition_hints;
    std::optional<Scopes> recovered;
    std::optional<LoopLines> loop_lines;
    if (module.sample_profile->probes.empty()) loop_lines.emplace(function, scope);
    std::vector<bool> shared, unprofiled;
    if (!module.sample_profile->probes.empty()) {
        using Origin = std::pair<std::uint32_t, std::uint32_t>;
        std::map<Origin, std::vector<std::size_t>> copies;
        for (std::size_t block = 0; block < count; ++block) {
            for (const auto& probe : function.blocks[block].probes) {
                if (probe.kind != sample::ProbeKind::Block) continue;
                auto& targets = copies[{probe.site ? probe.site->value + 1 : 0, probe.id}];
                if (targets.empty() || targets.back() != block) targets.push_back(block);
            }
        }
        struct CopiedCount {
            const std::vector<std::size_t>& blocks;
            std::uint64_t executions;
        };
        std::vector<CopiedCount> copied;
        for (const auto& [origin, blocks] : copies) {
            const auto [site, id] = origin;
            const auto code = scope(site ? std::optional(InlineSiteId{site - 1}) : std::nullopt);
            if (!code) continue;
            const auto samples = code->record->count({id, 0});
            if (!samples) continue;
            const auto executions = code->scaled(*samples);
            if (blocks.size() == 1 || executions == 0) {
                for (const auto block : blocks) {
                    auto& observation = known[block];
                    observation = std::max(observation.value_or(0), executions);
                }
            } else {
                copied.push_back({blocks, executions});
            }
        }
        known[function.entry.value] = scope.root().head;
        if (!copied.empty()) {
            // A uniquely observed block, or its straight-line neighbor,
            // can account for one copy before sharing the remaining count.
            const auto exact = [&](std::size_t at) -> std::optional<std::uint64_t> {
                if (known[at]) return known[at];
                const auto& block = function.blocks[at];
                if (block.predecessors.size() == 1) {
                    const auto from = block.predecessors.front().value;
                    if (function.blocks[from].terminator.successors.size() == 1 && known[from])
                        return known[from];
                }
                if (block.terminator.successors.size() == 1) {
                    const auto to = block.terminator.successors.front().value;
                    if (function.blocks[to].predecessors.size() == 1) return known[to];
                }
                return std::nullopt;
            };
            std::vector<std::optional<std::uint64_t>> portions(count);
            std::vector<std::size_t> unmeasured;
            for (const auto& [blocks, executions] : copied) {
                auto remaining = executions;
                unmeasured.clear();
                for (const auto block : blocks) {
                    if (const auto measured = exact(block)) {
                        if (*measured > remaining) {
                            unmeasured.clear();
                            break;
                        }
                        remaining -= *measured;
                    } else {
                        unmeasured.push_back(block);
                    }
                }
                for (std::size_t index = 0; index < unmeasured.size(); ++index) {
                    const auto portion = remaining / unmeasured.size() +
                        (index < remaining % unmeasured.size());
                    auto& estimate = portions[unmeasured[index]];
                    estimate = std::max(estimate.value_or(0), portion);
                }
            }
            shared.resize(count);
            for (std::size_t block = 0; block < count; ++block) {
                if (portions[block]) {
                    known[block] = portions[block];
                    shared[block] = true;
                }
            }
        }
    } else for (std::size_t block = 0; block < count; ++block) {
        const auto& value = function.blocks[block];
        each_sampled_place(function, scope, block, [&](SourceLocation location, std::optional<InlineSiteId> site,
                                                       const ManagedValue* call) {
            if (loop_lines->outside(block, location, site)) return;
            const auto code = scope(site);
            if (!code) {
                if (!site) return;
                if (!recovered) recovered.emplace(module, function, hir_module, true, lines);
                if (scope.entered_without_record(*site)) {
                    if (unprofiled.empty()) unprofiled.resize(count);
                    unprofiled[block] = true;
                }
                const auto adjacent = (*recovered)(site);
                if (!adjacent) return;
                const auto at = profile_key(location, adjacent->declaration);
                if (!at) return;
                if (const auto samples = adjacent->record->count(*at); samples && *samples) {
                    if (partition_hints.empty()) partition_hints.resize(count);
                    partition_hints[block] = std::max(partition_hints[block], adjacent->scaled(*samples));
                }
                return;
            }
            const auto at = profile_key(location, code->declaration);
            if (!at) return;
            // Code of a call that the profiled program inlined, and that the
            // compilation did not, ran as often as the inlined call was entered.
            auto samples = code->record->count(*at);
            if (!samples) samples = code->record->inlined_entries(at->offset);
            if (call && call->callee) {
                const auto targets = code->record->calls.find(*at);
                if (targets != code->record->calls.end()) {
                    const auto target = targets->second.find(hir_module.function(*call->callee).link_symbol);
                    // Several calls sharing a key can contribute to one target count.
                    if (target != targets->second.end() && target->second > samples.value_or(0) &&
                        std::ranges::none_of(value.values, [&](ValueId id) {
                            const auto& other = function.values[id.value];
                            return &other != call && other.kind == ValueKind::Call &&
                                   other.callee == call->callee && other.inline_site == site &&
                                   profile_key(scope.sample_location(other.location, id.value), code->declaration) == at;
                        })) {
                        samples = target->second;
                    }
                }
            }
            if (samples) known[block] = std::max(known[block].value_or(0), code->scaled(*samples));
        });
    }
    if (module.sample_profile->probes.empty()) reconcile_diamond_counts(function, unprofiled, known);
    const auto counts = infer_block_counts(
        count,
        [&](std::uint32_t block) -> const std::vector<BlockId>& {
            return function.blocks[block].terminator.successors;
        },
        known);
    std::vector<sample::BlockCount> result;
    result.reserve(count);
    for (std::size_t block = 0; block < count; ++block) {
        result.push_back({counts[block], known[block].has_value() && (shared.empty() || !shared[block]),
                          partition_hints.empty() ? 0 : partition_hints[block],
                          !known[block] && !unprofiled.empty() && unprofiled[block]});
    }
    return result;
}

namespace {

bool is_expect(const ManagedValue& value) {
    return value.kind == ValueKind::Intrinsic && value.intrinsic == IntrinsicOperation::Expect;
}

bool is_zero(const ManagedValue& value) {
    return value.kind == ValueKind::ConstantInteger && !value.integer && !value.integer_high;
}

} // namespace

std::optional<bool> expected_condition(const ManagedFunction& function, ValueId id) {
    const auto& value = function.values[id.value];
    if (is_expect(value)) return value.integer != 0 || value.integer_high != 0;
    if (value.kind == ValueKind::Unary && value.unary == UnaryOperation::IsZero) {
        if (const auto inner = expected_condition(function, value.operands.front())) return !*inner;
    }
    if (value.kind == ValueKind::Binary &&
        (value.binary == BinaryOperation::Equal || value.binary == BinaryOperation::NotEqual)) {
        for (const auto side : {0U, 1U}) {
            const auto& hint = function.values[value.operands[side].value];
            const auto& literal = function.values[value.operands[1U - side].value];
            if (is_expect(hint) && literal.kind == ValueKind::ConstantInteger &&
                hint.type == literal.type) {
                const bool equal = hint.integer == literal.integer &&
                                   hint.integer_high == literal.integer_high;
                return value.binary == BinaryOperation::Equal ? equal : !equal;
            }
        }
    }
    return std::nullopt;
}

namespace {

// A zero result requires all selected bits to be clear. Leave one-bit
// tests even and use a conservative floor for sparse multi-bit tests.
std::uint64_t comparison_probability(const ManagedFunction& function, ValueId condition) {
    const auto& value = function.values[condition.value];
    if (value.kind == ValueKind::Unary && value.unary == UnaryOperation::IsZero)
        return branch_certain - comparison_probability(function, value.operands.front());
    if (value.kind != ValueKind::Binary ||
        (value.binary != BinaryOperation::Equal && value.binary != BinaryOperation::NotEqual))
        return branch_certain / 2;

    for (const auto side : {0U, 1U}) {
        const auto& masked = function.values[value.operands[side].value];
        if (!is_zero(function.values[value.operands[1U - side].value]) ||
            masked.kind != ValueKind::Binary || masked.binary != BinaryOperation::BitAnd)
            continue;
        for (const auto operand : masked.operands) {
            const auto& mask = function.values[operand.value];
            if (mask.kind != ValueKind::ConstantInteger) continue;
            const auto bits = std::popcount(mask.integer) + std::popcount(mask.integer_high);
            const auto zero = branch_certain >> std::min(bits, 4);
            return value.binary == BinaryOperation::Equal ? zero : branch_certain - zero;
        }
    }
    return branch_certain / 2;
}

} // namespace

void apply_path_hints(ManagedFunction& function, std::span<const PathHint> hints,
                      Diagnostics& diagnostics) {
    if (hints.empty()) return;
    // Walk back through paths that must reach the statement. At a fork
    // which reaches it either way there is no preference.
    std::vector<unsigned> reached(function.blocks.size());
    std::vector<BlockId> work, forks;
    for (const auto& hint : hints) {
        work.push_back(hint.block);
        for (std::size_t i = 0; i < work.size(); ++i) {
            for (const auto from : function.blocks[work[i].value].predecessors) {
                if (from == hint.block) continue;
                const auto& term = function.blocks[from.value].terminator;
                auto& count = reached[from.value];
                if (!count++ && term.successors.size() > 1) forks.push_back(from);
                if (count == term.successors.size()) work.push_back(from);
            }
        }
        for (const auto from : forks) {
            auto& block = function.blocks[from.value];
            auto& term = block.terminator;
            if (term.kind != TerminatorKind::ConditionalBranch || reached[from.value] != 1) continue;
            const auto yes = term.successors[0];
            const bool includes = yes == hint.block ||
                (reached[yes.value] && reached[yes.value] == function.blocks[yes.value].terminator.successors.size());
            const bool expected = includes == hint.likely;
            if (const auto prior = expected_condition(function, *term.value)) {
                if (*prior != expected)
                    diagnostics.warning(term.location, "contradictory likelihood hints on the same branch");
                continue;
            }
            ManagedValue value;
            value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
            value.kind = ValueKind::Intrinsic;
            value.type = function.values[term.value->value].type;
            value.location = hint.location;
            value.intrinsic = IntrinsicOperation::Expect;
            value.integer = expected;
            value.operands.push_back(*term.value);
            block.values.push_back(value.id);
            term.value = value.id;
            function.values.push_back(std::move(value));
        }
        for (const auto id : work) reached[id.value] = 0;
        for (const auto id : forks) reached[id.value] = 0;
        work.clear();
        forks.clear();
    }
}

std::uint64_t condition_probability(const ManagedFunction& function, ValueId condition) {
    if (const auto expected = expected_condition(function, condition)) {
        constexpr auto likely = 9 * branch_certain / 10;
        return *expected ? likely : branch_certain - likely;
    }
    return comparison_probability(function, condition);
}

std::optional<std::uint64_t> loop_exit_retest_probability(
    const ManagedFunction& function, BlockId block) {
    const auto zero_test = [&](ValueId id) -> std::optional<std::pair<ValueId, bool>> {
        const auto& value = function.values[id.value];
        if (value.kind == ValueKind::Unary && value.unary == UnaryOperation::IsZero) {
            return std::pair{value.operands.front(), true};
        }
        if (value.kind != ValueKind::Binary ||
            (value.binary != BinaryOperation::Equal && value.binary != BinaryOperation::NotEqual))
            return std::nullopt;
        for (const auto side : {0U, 1U}) {
            if (is_zero(function.values[value.operands[side].value]))
                return std::pair{value.operands[1U - side], value.binary == BinaryOperation::Equal};
        }
        return std::nullopt;
    };
    const auto& join = function.blocks[block.value];
    if (!join.terminator.value) return std::nullopt;
    const auto retest = zero_test(*join.terminator.value);
    if (!retest) return std::nullopt;

    struct Exit {
        BlockId branch;
        unsigned side;
    };
    const auto chase_exit = [&](BlockId from) -> std::optional<Exit> {
        auto to = block;
        for (unsigned depth = 0; depth < 8; ++depth) {
            const auto& pred = function.blocks[from.value];
            const auto& term = pred.terminator;
            if (term.kind == TerminatorKind::ConditionalBranch && term.value &&
                term.successors.size() == 2 && term.successors[0] != term.successors[1])
                return Exit{from, term.successors[0] == to ? 0U : 1U};
            if (term.kind != TerminatorKind::Branch || pred.predecessors.size() != 1) break;
            to = from;
            from = pred.predecessors.front();
        }
        return std::nullopt;
    };
    const auto reaches = [&](BlockId from, BlockId to) {
        for (unsigned depth = 0; depth < 8; ++depth) {
            if (from == to) return true;
            const auto& next = function.blocks[from.value];
            if (next.terminator.kind != TerminatorKind::Branch || next.predecessors.size() != 1)
                break;
            from = next.terminator.successors.front();
        }
        return false;
    };
    const auto estimate = [&](ValueId counter, unsigned counter_side,
                              ValueId predicate, unsigned early_side) {
        const auto hinted = [&](ValueId condition, std::uint64_t fallback) {
            const auto expect = expected_condition(function, condition);
            return expect ? (*expect ? 9 : 1) * branch_certain / 10 : fallback;
        };
        const auto odds = [](std::uint64_t truth, unsigned side) {
            return side == 0 ? truth : branch_certain - truth;
        };
        const auto default_exit = branch_certain / static_loop_iterations;
        const auto exhausted = odds(hinted(counter, odds(default_exit, counter_side)), counter_side);
        const auto early_exit = odds(hinted(predicate, comparison_probability(function, predicate)),
                                     early_side);
        const auto stopped = apply_branch_probability(branch_certain - exhausted, early_exit);
        // Both exit masses would be multiplied by the same sum of
        // continuation probabilities over successive trips.
        const auto zero = exhausted * branch_certain / (exhausted + stopped);
        return retest->second ? zero : branch_certain - zero;
    };

    // Short-circuit lowering can join the two paths before branching.
    // The counter's zero edge supplies a constant to the predicate phi.
    if (join.predecessors.size() == 1) {
        const auto exit = chase_exit(join.predecessors.front());
        if (!exit) return std::nullopt;
        const auto& dispatch = function.blocks[exit->branch.value];
        const auto condition = *dispatch.terminator.value;
        const auto test = zero_test(condition);
        const auto& phi = function.values[test ? test->first.value : condition.value];
        if (phi.kind != ValueKind::Phi || phi.incoming.size() != 2 ||
            std::find(dispatch.values.begin(), dispatch.values.end(), phi.id) == dispatch.values.end())
            return std::nullopt;
        const bool exits_on_zero = (test && test->second) == (exit->side == 0);
        for (unsigned side = 0; side < 2; ++side) {
            const auto& bypass = phi.incoming[side];
            const auto& check = phi.incoming[1 - side];
            const auto& bypass_value = function.values[bypass.value.value];
            if (bypass_value.kind != ValueKind::ConstantInteger || is_zero(bypass_value) != exits_on_zero)
                continue;
            const auto& header = function.blocks[bypass.predecessor.value].terminator;
            const auto& early = function.blocks[check.predecessor.value];
            if (header.kind != TerminatorKind::ConditionalBranch || !header.value ||
                early.terminator.kind != TerminatorKind::Branch ||
                early.predecessors != std::vector<BlockId>{bypass.predecessor}) continue;
            const auto counter = zero_test(*header.value);
            if (!counter || counter->first != retest->first) continue;
            const unsigned zero_side = counter->second ? 0U : 1U;
            if (header.successors[zero_side] != exit->branch ||
                header.successors[1 - zero_side] != early.id ||
                !reaches(dispatch.terminator.successors[1 - exit->side], bypass.predecessor)) continue;
            return estimate(*header.value, zero_side, check.value, exits_on_zero ? 1U : 0U);
        }
        return std::nullopt;
    }

    if (join.predecessors.size() != 2) return std::nullopt;
    auto counted = chase_exit(join.predecessors[0]);
    auto early = chase_exit(join.predecessors[1]);
    if (!counted || !early || counted->branch == early->branch) return std::nullopt;
    for (unsigned side = 0; side < 2; ++side, std::swap(counted, early)) {
        const auto& header = function.blocks[counted->branch.value].terminator;
        const auto& test = function.blocks[early->branch.value].terminator;
        const auto counter = zero_test(*header.value);
        if (!counter || counter->first != retest->first ||
            counter->second != (counted->side == 0) ||
            function.blocks[early->branch.value].predecessors.size() != 1 ||
            !reaches(header.successors[1 - counted->side], early->branch) ||
            !reaches(test.successors[1 - early->side], counted->branch))
            continue;

        return estimate(*header.value, counted->side, *test.value, early->side);
    }
    return std::nullopt;
}

// A cycle with an exit to a cold call need not take that exit. Start
// at the calls and traps, adding a predecessor only on its last edge.
static std::vector<bool> cold_paths(const ManagedFunction& function, const hir::Module& module,
                                    bool propagate = true) {
    const auto count = function.blocks.size();
    std::vector<bool> ends(count);
    std::vector<std::size_t> open(count);
    std::vector<BlockId> pending;
    const auto end = [&](BlockId block) {
        ends[block.value] = true;
        pending.push_back(block);
    };
    for (const auto& block : function.blocks) {
        open[block.id.value] = block.terminator.successors.size();
        if (block.terminator.kind == TerminatorKind::Trap ||
            block.terminator.kind == TerminatorKind::Unreachable ||
            (!module.has_sample_profile && std::ranges::any_of(block.values, [&](ValueId id) {
                const auto& value = function.values[id.value];
                if (value.kind != ValueKind::Call || !value.callee) return false;
                const auto& callee = module.function(*value.callee);
                return callee.temperature == hir::FunctionTemperature::Cold || callee.noreturn();
            }))) end(block.id);
    }
    if (!propagate) return ends;
    while (!pending.empty()) {
        const auto block = pending.back();
        pending.pop_back();
        for (const auto from : function.blocks[block.value].predecessors)
            if (!ends[from.value] && --open[from.value] == 0) end(from);
    }
    return ends;
}

std::vector<std::optional<BranchPrediction>> predict_branches(
    const ManagedFunction& function, const hir::Module& module) {
    const auto count = function.blocks.size();
    std::vector<std::optional<BranchPrediction>> predictions(count);
    if (function.entry.value >= count ||
        std::ranges::none_of(function.blocks, [](const auto& block) {
            return block.terminator.kind == TerminatorKind::ConditionalBranch;
        })) return predictions;
    const auto successors = [&](std::uint32_t block) -> const auto& {
        return function.blocks[block].terminator.successors;
    };
    const auto predecessors = [&](std::uint32_t block) -> const auto& {
        return function.blocks[block].predecessors;
    };
    const Dominance dominance(count, function.entry.value, successors, predecessors);
    const auto loops = natural_loops(count, successors, predecessors, dominance);
    std::vector<const NaturalLoop*> innermost(count);
    for (const auto& loop : loops) {
        for (std::uint32_t block = 0; block < count; ++block) {
            if (loop.members[block] &&
                (!innermost[block] || loop.size < innermost[block]->size))
                innermost[block] = &loop;
        }
    }
    // In a sampled group keep the original fallback for missing counts:
    // only direct trap and unreachable successors have near-zero odds.
    const auto cold = cold_paths(function, module, !module.has_sample_profile);
    struct BlockEvidence {
        bool calls{};
        bool stores{};
    };
    std::vector<BlockEvidence> evidence(count);
    for (const auto& block : function.blocks) {
        auto& facts = evidence[block.id.value];
        for (const auto id : block.values) {
            const auto kind = function.values[id.value].kind;
            facts.calls |= kind == ValueKind::Call;
            facts.stores |= kind == ValueKind::PointerStore || kind == ValueKind::GlobalStore;
        }
    }
    std::optional<Dominance> postdominance;
    const auto guarded = [&](std::uint32_t from, std::uint32_t target, std::uint32_t other) {
        if (target == from || !dominance.dominates(from, target)) return false;
        if (!postdominance) {
            const auto exit = static_cast<std::uint32_t>(count);
            std::vector<std::vector<BlockId>> forward(count + 1), reverse(count + 1);
            for (std::uint32_t block = 0; block < count; ++block) {
                forward[block] = successors(block);
                if (forward[block].empty()) forward[block].push_back({exit});
                for (const auto to : forward[block]) reverse[to.value].push_back({block});
            }
            postdominance.emplace(count + 1, exit,
                [&](auto id) -> const auto& { return reverse[id]; },
                [&](auto id) -> const auto& { return forward[id]; });
        }
        return postdominance->reachable(other) && !postdominance->dominates(target, other);
    };

    for (const auto& block : function.blocks) {
        const auto& term = block.terminator;
        if (term.kind != TerminatorKind::ConditionalBranch || !term.value ||
            term.successors.size() != 2 || term.successors[0] == term.successors[1]) continue;
        const auto from = block.id.value;
        const auto truth = term.successors[0].value;
        const auto falsity = term.successors[1].value;
        const auto towards = [](bool yes, std::uint64_t odds) {
            return yes ? odds : branch_certain - odds;
        };
        auto probability = branch_certain / 2;
        const auto* loop = innermost[from];
        const auto& first = evidence[truth];
        const auto& second = evidence[falsity];
        const auto expected = expected_condition(function, *term.value);
        if (expected) {
            probability = towards(*expected, 9 * branch_certain / 10);
        } else if (cold[truth] != cold[falsity]) {
            const auto target = cold[truth] ? truth : falsity;
            const bool trap = module.has_sample_profile ||
                              function.blocks[target].terminator.kind == TerminatorKind::Trap;
            probability = towards(cold[falsity], trap ? branch_certain - 1 : 99 * branch_certain / 100);
        } else if (loop && loop->members[truth] != loop->members[falsity]) {
            probability = towards(loop->members[truth],
                                  branch_certain - branch_certain / static_loop_iterations);
        } else {
            probability = comparison_probability(function, *term.value);
            const auto combine = [&](bool towards_truth, unsigned percentage) {
                probability = combine_branch_probabilities(
                    probability, towards(towards_truth, percentage * branch_certain / 100));
            };
            // Avoid counting a call followed by a store or return twice.
            const bool call_truth = first.calls && guarded(from, truth, falsity);
            const bool call_falsity = second.calls && guarded(from, falsity, truth);
            if (call_truth != call_falsity) {
                combine(call_falsity, 67);
            } else {
                const bool store_truth = first.stores && guarded(from, truth, falsity);
                const bool store_falsity = second.stores && guarded(from, falsity, truth);
                if (store_truth != store_falsity) combine(store_falsity, 55);
            }
        }
        const bool hinted = !module.has_sample_profile && (expected || cold[truth] != cold[falsity]);
        predictions[from] = BranchPrediction{truth, falsity, probability, hinted};
    }
    return predictions;
}

std::vector<bool> rare_blocks(const ManagedFunction& function, const hir::Module& module) {
    const auto count = function.blocks.size();
    const auto ends = cold_paths(function, module);
    std::vector<bool> rare(count, true);
    std::vector<BlockId> pending;
    const auto enter = [&](BlockId block) {
        if (!rare[block.value] || ends[block.value]) return;
        rare[block.value] = false;
        pending.push_back(block);
    };
    enter(function.entry);
    while (!pending.empty()) {
        const auto& term = function.blocks[pending.back().value].terminator;
        pending.pop_back();
        const auto expected = term.kind == TerminatorKind::ConditionalBranch && term.value && term.successors.size() == 2
            ? expected_condition(function, *term.value) : std::nullopt;
        if (expected) enter(term.successors[*expected ? 0 : 1]);
        else for (const auto next : term.successors) enter(next);
    }
    return rare;
}

// Repeated computed gotos to the same handlers are one dispatch for
// estimating flow. Otherwise reverse postorder gives earlier handlers
// credit for visits from their peers and ignores the edges going back.
// MIR lists the targets of a computed goto in function label order.
static const std::vector<BlockId>* repeated_dispatch(const ManagedFunction& function) {
    if (function.labels.empty()) return nullptr;
    const std::vector<BlockId>* targets = nullptr;
    bool repeated = false;
    for (const auto& block : function.blocks) {
        const auto& term = block.terminator;
        if (term.kind != TerminatorKind::IndirectBranch || term.successors.empty()) continue;
        if (term.successors.size() == 1 || (targets && *targets != term.successors)) return nullptr;
        repeated = targets != nullptr;
        targets = &term.successors;
    }
    return repeated ? targets : nullptr;
}

std::vector<std::uint64_t> block_frequencies(const ManagedModule& module,
                                             const ManagedFunction& function,
                                             const hir::Module& hir_module,
                                             std::uint64_t entry) {
    auto counts = sample_block_counts(module, function, hir_module);
    if (!counts.empty() && counts[function.entry.value].executions != 0) {
        std::vector<std::uint64_t> result;
        result.reserve(counts.size());
        for (const auto count : counts) result.push_back(count.executions);
        return result;
    }
    const auto count = function.blocks.size();
    if (function.entry.value >= count) return std::vector<std::uint64_t>(count, 1);
    const auto predictions = predict_branches(function, hir_module);
    // Give the dispatch a common loop header in the frequency graph
    // alone. Only predecessors of the handlers need replacement.
    const auto* targets = repeated_dispatch(function);
    std::vector<BlockId> to_header, dispatches;
    std::vector<std::vector<BlockId>> incoming;
    if (targets) {
        const BlockId header{static_cast<std::uint32_t>(count)};
        to_header.push_back(header);
        incoming.resize(count);
        for (const auto& block : function.blocks)
            if (block.terminator.kind == TerminatorKind::IndirectBranch &&
                !block.terminator.successors.empty())
                dispatches.push_back(block.id);
        for (const auto target : *targets) {
            auto& edges = incoming[target.value];
            for (const auto pred : function.blocks[target.value].predecessors)
                if (function.blocks[pred.value].terminator.kind != TerminatorKind::IndirectBranch)
                    edges.push_back(pred);
            edges.push_back(header);
        }
    }
    const auto successors = [&](std::uint32_t block) -> const auto& {
        if (block == count) return *targets;
        const auto& term = function.blocks[block].terminator;
        if (targets && term.kind == TerminatorKind::IndirectBranch && !term.successors.empty())
            return to_header;
        return term.successors;
    };
    const auto predecessors = [&](std::uint32_t block) -> const auto& {
        if (block == count) return dispatches;
        if (targets && !incoming[block].empty()) return incoming[block];
        return function.blocks[block].predecessors;
    };
    const auto nodes = count + (targets != nullptr);
    const Dominance dominance(nodes, function.entry.value, successors, predecessors);
    const auto loops = natural_loops(nodes, successors, predecessors, dominance);
    auto result = static_block_frequencies(
        nodes, function.entry.value, successors, predecessors, dominance, loops,
        [&](std::uint32_t from, std::uint32_t to) {
            if (from < count && predictions[from]) {
                const auto& prediction = *predictions[from];
                return prediction.truth == to ? prediction.taken : branch_certain - prediction.taken;
            }
            return branch_certain / std::max<std::size_t>(1, successors(from).size());
        });
    result.resize(count);
    for (auto& frequency : result)
        frequency = std::max<std::uint64_t>(1, apply_branch_probability(entry, frequency));
    return result;
}

} // namespace cross::mir
