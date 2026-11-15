// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_profile.hpp"

#include "common/control_flow.hpp"
#include "common/sample_profile.hpp"
#include "common/source.hpp"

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

std::vector<std::uint64_t> sample_block_counts(const ManagedModule& module,
                                               const ManagedFunction& function,
                                               const hir::Module& hir_module) {
    if (!module.sample_profile) return {};
    const auto* record = module.sample_profile->find(
        hir_module.function(function.source).link_symbol);
    if (!record) return {};
    const auto count = function.blocks.size();
    for (std::size_t block = 0; block < count; ++block) {
        if (function.blocks[block].id.value != block) return {};
    }
    const auto declared = [&](hir::FunctionId id) {
        return written_location(hir_module.function(id).location).line;
    };
    // A line relative to the declaration of the function it is written in.
    // Code written before that line, which a profile gives offset zero
    // with the declaration's own code, reads no count.
    const auto key = [](SourceLocation location,
                        unsigned declaration) -> std::optional<sample::Key> {
        const auto written = written_location(location);
        if (!written.valid() || written.line == 0 || written.line < declaration) {
            return std::nullopt;
        }
        return sample::Key{written.line - declaration, location.discriminator};
    };
    // The record of the code of an inlined call, and the declaration line
    // of its callee.
    struct Scope {
        const sample::Record* record{};
        unsigned declaration{};
    };
    std::vector<std::optional<std::optional<Scope>>> scopes(function.inline_sites.size());
    const auto scope = [&](const auto& self,
                           std::optional<InlineSiteId> site) -> std::optional<Scope> {
        if (!site) return Scope{record, declared(function.source)};
        if (site->value >= scopes.size()) return std::nullopt;
        auto& memo = scopes[site->value];
        if (memo) return *memo;
        memo = std::optional<Scope>{};
        const auto& call = function.inline_sites[site->value];
        if (const auto parent = self(self, call.parent)) {
            if (const auto at = key(call.location, parent->declaration)) {
                if (const auto* inlined = parent->record->inlined_at(
                        *at, hir_module.function(call.callee).link_symbol)) {
                    memo = Scope{inlined, declared(call.callee)};
                }
            }
        }
        return *memo;
    };
    std::vector<std::optional<std::uint64_t>> known(count);
    for (std::size_t block = 0; block < count; ++block) {
        const auto observe = [&](SourceLocation location, std::optional<InlineSiteId> site) {
            const auto code = scope(scope, site);
            if (!code) return;
            const auto at = key(location, code->declaration);
            if (!at) return;
            if (const auto samples = code->record->count(*at)) {
                known[block] = std::max(known[block].value_or(0), *samples);
            }
        };
        const auto& value = function.blocks[block];
        for (const auto id : value.values) {
            observe(function.values[id.value].location, function.values[id.value].inline_site);
        }
        observe(value.terminator.location, value.terminator.inline_site);
    }
    return infer_block_counts(
        count,
        [&](std::uint32_t block) -> const std::vector<BlockId>& {
            return function.blocks[block].terminator.successors;
        },
        known);
}

} // namespace cross::mir
