// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "linker/link.hpp"

#include <map>
#include <set>
#include <string_view>
#include <tuple>

namespace cross::linker {

// Only compare whole functions within a single script input description.
// A conservative first class consists of relocation-free leaf functions.
inline void fold_functions(std::span<const std::unique_ptr<Placement>> placements,
                           std::span<InputSection* const> sections, std::deque<Symbol>& symbols,
                           const Target& target, bool safe) {
    std::set<InputSection*> functions, distinct;
    std::set<InputFile*> seen;
    for (auto* section : sections) {
        auto& file = *section->file;
        if (seen.insert(&file).second) for (auto& symbol : file.symbols) {
            if (!symbol.shndx || symbol.shndx >= file.sections.size()) continue;
            auto* body = file.sections[symbol.shndx].get();
            if (!body || symbol.type != elf::stt_func) continue;
            if (symbol.value == 0 && symbol.size == body->size) functions.insert(body);
            else distinct.insert(body);
            if (safe && symbol.global && !symbol.global->hidden) distinct.insert(body);
        }
        if (!safe || !section->alloc() || section->name == ".eh_frame") continue;
        for (const auto& r : section->relocations) {
            if (!target.address_reference(r.type) || r.symbol.value >= file.symbols.size()) continue;
            const auto& symbol = file.symbols[r.symbol.value];
            if (symbol.global) distinct.insert(symbol.global->section);
            else if (symbol.shndx < file.sections.size()) distinct.insert(file.sections[symbol.shndx].get());
        }
    }
    for (auto& placement : placements) for (auto& item : placement->items) {
        std::map<std::tuple<std::uint64_t,std::string_view>,InputSection*> leaders;
        for (auto* s : item.sections) {
            if (!functions.contains(s) || distinct.contains(s) || !s->included() || s->keep || s->group ||
                s->flags != (elf::shf_execinstr | elf::shf_alloc) || !s->name.starts_with(".text.") ||
                !s->relocations.empty() || !s->dependents.empty() || s->data.empty() ||
                !s->probe_parts.empty() || !s->block_profile.empty()) continue;
            std::string_view text(reinterpret_cast<const char*>(s->data.data()),s->data.size());
            auto [leader, first] = leaders.emplace(std::tuple{s->alignment,text},s);
            if (first) continue;
            s->replacement = leader->second;
            s->discarded = true;
        }
    }
    for (auto& symbol : symbols)
        if (symbol.section && symbol.section->replacement) symbol.section = symbol.section->replacement;
}

} // namespace cross::linker
