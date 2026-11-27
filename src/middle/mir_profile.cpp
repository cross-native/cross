// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_profile.hpp"

#include "common/control_flow.hpp"
#include "common/sample_profile.hpp"
#include "common/source.hpp"
#include "common/uint128.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <tuple>

namespace cross::mir {

void assign_discriminators(ManagedModule& module) {
    for (auto& function : module.functions) {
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
            const auto assign = [&](SourceLocation& location,
                                    std::optional<InlineSiteId> site) {
                if (!location.valid()) return;
                const auto written = written_location(location);
                if (!written.valid()) return;
                const Line line{site ? site->value + 1 : 0,
                                reinterpret_cast<std::uintptr_t>(written.file), written.line};
                const auto [found, inserted] = here.try_emplace(line, 0U);
                if (inserted) found->second = next[line]++;
                location.discriminator = found->second;
            };
            for (const auto id : block.values) {
                auto& value = function.values[id.value];
                assign(value.location, value.inline_site);
            }
            assign(block.terminator.location, block.terminator.inline_site);
        }
    }
}

namespace {

// A line relative to the declaration of the function it is written in.
// Code written before that line, which a profile gives offset zero with
// the declaration's own code, reads no count.
std::optional<sample::Key> profile_key(SourceLocation location, unsigned declaration) {
    const auto written = written_location(location);
    if (!written.valid() || written.line == 0 || written.line < declaration) return std::nullopt;
    return sample::Key{written.line - declaration, location.discriminator};
}

// The record that counts the code of the function or of one of its
// inlined calls, the declaration line of its function, and the share of
// the record's counts that belongs to this code: all of them, or, for the
// callee's own record read for a call that the profiled program did not
// inline, the call's count over the callee's entries.
struct Scope {
    const sample::Record* record{};
    unsigned declaration{};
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
    Scopes(const sample::Profile& profile, const ManagedFunction& function,
           const hir::Module& hir_module)
        : profile_(profile), function_(function), hir_module_(hir_module),
          record_(profile.find(hir_module.function(function.source).link_symbol)),
          memo_(function.inline_sites.size()) {}

    [[nodiscard]] bool recorded() const { return record_ != nullptr; }

    std::optional<Scope> operator()(std::optional<InlineSiteId> site) {
        if (!record_) return std::nullopt;
        if (!site) return Scope{record_, declared(function_.source)};
        if (site->value >= memo_.size()) return std::nullopt;
        if (!memo_[site->value])
            memo_[site->value] = resolve(function_.inline_sites[site->value]);
        return *memo_[site->value];
    }

private:
    [[nodiscard]] unsigned declared(hir::FunctionId id) const {
        return written_location(hir_module_.function(id).location).line;
    }

    std::optional<Scope> resolve(const InlineSite& call) {
        const auto parent = (*this)(call.parent);
        if (!parent) return std::nullopt;
        const auto at = profile_key(call.location, parent->declaration);
        if (!at) return std::nullopt;
        const auto& callee = hir_module_.function(call.callee).link_symbol;
        if (const auto* inlined = parent->record->inlined_at(*at, callee))
            return Scope{inlined, declared(call.callee), parent->calls, parent->entries};
        // The profiled program called the callee here: its own record
        // counts all of its calls, and this one takes its share.
        const auto* own = profile_.find(callee);
        if (!own || own->entries() == 0) return std::nullopt;
        return Scope{own, declared(call.callee),
                     parent->scaled(parent->record->calls_on(at->offset, callee)),
                     own->entries()};
    }

    const sample::Profile& profile_;
    const ManagedFunction& function_;
    const hir::Module& hir_module_;
    const sample::Record* record_;
    std::vector<std::optional<std::optional<Scope>>> memo_;
};

// A line shared by both paths can give one arm the whole diamond's count.
// Recover its share when both ends corroborate that count and the other
// arm has an independent, smaller count. Without a sample on that arm,
// a residual within the same tolerance counts as zero.
void reconcile_diamond_counts(const ManagedFunction& function,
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
            other = 0;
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
    Scopes scopes(*module.sample_profile, function, hir_module);
    const auto code = scopes(call.inline_site);
    if (!code) return std::nullopt;
    const auto at = profile_key(call.location, code->declaration);
    if (!at) return std::nullopt;
    return code->scaled(
        code->record->calls_on(at->offset, hir_module.function(*call.callee).link_symbol));
}

std::vector<sample::BlockCount> sample_block_counts(const ManagedModule& module,
                                               const ManagedFunction& function,
                                               const hir::Module& hir_module) {
    if (!module.sample_profile) return {};
    Scopes scope(*module.sample_profile, function, hir_module);
    if (!scope.recorded()) return {};
    const auto count = function.blocks.size();
    for (std::size_t block = 0; block < count; ++block) {
        if (function.blocks[block].id.value != block) return {};
    }
    std::vector<std::optional<std::uint64_t>> known(count);
    for (std::size_t block = 0; block < count; ++block) {
        const auto observe = [&](SourceLocation location, std::optional<InlineSiteId> site) {
            const auto code = scope(site);
            if (!code) return;
            const auto at = profile_key(location, code->declaration);
            if (!at) return;
            // Code of a call that the profiled program inlined, and that the
            // compilation did not, ran as often as the inlined call was entered.
            auto samples = code->record->count(*at);
            if (!samples) samples = code->record->inlined_entries(at->offset);
            if (samples) known[block] = std::max(known[block].value_or(0), code->scaled(*samples));
        };
        const auto& value = function.blocks[block];
        for (const auto id : value.values) {
            observe(function.values[id.value].location, function.values[id.value].inline_site);
        }
        observe(value.terminator.location, value.terminator.inline_site);
    }
    reconcile_diamond_counts(function, known);
    const auto counts = infer_block_counts(
        count,
        [&](std::uint32_t block) -> const std::vector<BlockId>& {
            return function.blocks[block].terminator.successors;
        },
        known);
    std::vector<sample::BlockCount> result;
    result.reserve(count);
    for (std::size_t block = 0; block < count; ++block) {
        result.push_back({counts[block], known[block].has_value()});
    }
    return result;
}

std::vector<std::uint64_t> block_frequencies(const ManagedModule& module,
                                             const ManagedFunction& function,
                                             const hir::Module& hir_module,
                                             std::uint64_t entry, unsigned iterations) {
    auto counts = sample_block_counts(module, function, hir_module);
    if (!counts.empty() && counts[function.entry.value].executions != 0) {
        std::vector<std::uint64_t> result;
        result.reserve(counts.size());
        for (const auto count : counts) result.push_back(count.executions);
        return result;
    }
    const auto count = function.blocks.size();
    std::vector<bool> traps(count), calls(count);
    for (std::size_t index = 0; index < count; ++index) {
        const auto& block = function.blocks[index];
        traps[index] = block.terminator.successors.empty() &&
            (block.terminator.kind == TerminatorKind::Trap ||
             block.terminator.kind == TerminatorKind::Unreachable);
        calls[index] = std::any_of(block.values.begin(), block.values.end(), [&](ValueId id) {
            return function.values[id.value].kind == ValueKind::Call;
        });
    }
    return static_block_frequencies(
        count, function.entry.value,
        [&](std::uint32_t block) -> const std::vector<BlockId>& {
            return function.blocks[block].terminator.successors;
        },
        [&](std::uint32_t block) -> const std::vector<BlockId>& {
            return function.blocks[block].predecessors;
        },
        traps, calls, entry, iterations);
}

} // namespace cross::mir
