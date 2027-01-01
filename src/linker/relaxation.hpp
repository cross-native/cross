// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "linker/linker.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace cross::linker {

// A relaxation pass always reads the original contents. Alignment may need
// to give bytes back after an earlier instruction shrinks on a later pass.
class Relaxation {
    using Offset = std::uint64_t;
    struct Cut {
        Offset start, end, removed;
        bool operator==(const Cut&) const = default;
    };
    struct Offsets {
        std::vector<Cut> cuts;
        Offset at(Offset offset) const {
            auto i = std::upper_bound(cuts.begin(), cuts.end(), offset,
                [](Offset x, const Cut& cut) { return x < cut.start; });
            if (i == cuts.begin()) return offset;
            --i;
            return std::max(offset, i->end) - i->removed;
        }
        Offset removed() const { return cuts.empty() ? 0 : cuts.back().removed; }
    };
public:
    struct Section {
        InputSection& input;
        std::vector<std::uint8_t> original;
        std::vector<assembler::Relocation> relocations;
        std::vector<sample::BlockRange> blocks;
        std::vector<sample::ProbePart> probes;
        Offsets previous, next;
        std::set<Offset> entries;
        bool interior_entry(Offset start, Offset length) const {
            const auto next_entry = entries.upper_bound(start);
            return next_entry != entries.end() && *next_entry - start < length;
        }
        explicit Section(InputSection& s)
            : input(s), original(s.data), relocations(s.relocations), blocks(s.block_profile), probes(s.probe_parts) {}
        void remove(Offset start, Offset length, const RelocationContext& context) {
            if (!length) return;
            if ((!next.cuts.empty() && next.cuts.back().end > start) ||
                start > original.size() || length > original.size() - start)
                return context.error(start, "invalid or overlapping relaxation");
            next.cuts.push_back({start, start + length, next.removed() + length});
        }
        bool finish() {
            auto& bytes = input.data;
            Offset start = 0, out = 0;
            auto copy = [&](Offset end) {
                if (start != out) std::move(bytes.data() + start, bytes.data() + end, bytes.data() + out);
                out += end - start;
            };
            for (auto& cut : next.cuts) {
                copy(cut.start);
                start = cut.end;
            }
            copy(bytes.size());
            bytes.resize(out);
            input.size = out;
            for (auto& r : input.relocations) r.offset = next.at(r.offset);
            input.block_profile = blocks;
            for (auto& b : input.block_profile) {
                b.size = next.at(b.offset + b.size) - next.at(b.offset);
                b.offset = next.at(b.offset);
            }
            input.probe_parts = probes;
            for (auto& p : input.probe_parts) p.offset = next.at(p.offset);
            const bool changed = next.cuts != previous.cuts;
            previous = std::move(next);
            next = {};
            return changed;
        }
    };

    template<class Candidate, class Rewrite>
    bool run(std::span<OutputSection* const> outputs, const ContextFactory& context,
             Candidate candidate, Rewrite rewrite) {
        if (!initialized) {
            initialized = true;
            std::set<InputFile*> files;
            for (auto* output : outputs) for (auto* s : output->sections) {
                if (!s->included() || s->nobits() || !s->file || !candidate(*s)) continue;
                sections.try_emplace(s,*s);
                files.insert(s->file);
            }
            for (auto* file : files) {
                for (auto& symbol : file->symbols) {
                    if (symbol.shndx >= file->sections.size()) continue;
                    const auto i = sections.find(file->sections[symbol.shndx].get());
                    if (i == sections.end()) continue;
                    symbols.push_back({&symbol, &i->second, symbol.value, symbol.size});
                    if (symbol.global || symbol.type == elf::stt_func)
                        i->second.entries.insert(symbol.value);
                }
                for (auto& s : file->sections) if (s && s->included()) {
                    for (std::size_t j = 0; j < s->relocations.size(); ++j) {
                        auto& r = s->relocations[j];
                        if (r.addend <= 0 || r.symbol.value >= file->symbols.size()) continue;
                        auto& symbol = file->symbols[r.symbol.value];
                        if (symbol.type != elf::stt_section || symbol.shndx >= file->sections.size()) continue;
                        auto i = sections.find(file->sections[symbol.shndx].get());
                        if (i != sections.end()) references.push_back({s.get(),j,&i->second,Offset(r.addend)});
                    }
                }
            }
        }
        for (auto& [section, state] : sections) {
            section->data = state.original;
            section->relocations = state.relocations;
            rewrite(state, *context(*section));
        }
        bool changed = false;
        for (auto& [_, state] : sections) changed |= state.finish();
        // Publish only after all range decisions saw the same layout.
        for (auto& [symbol, section, value, size] : symbols) {
            symbol->value = section->previous.at(value);
            symbol->size = section->previous.at(value + size) - symbol->value;
            if (auto* g = symbol->global; g && g->section == &section->input) {
                g->value = symbol->value;
                g->size = symbol->size;
            }
        }
        for (auto& [source, index, dest, addend] : references)
            source->relocations[index].addend = static_cast<std::int64_t>(dest->previous.at(addend));
        return changed;
    }
private:
    struct Definition { FileSymbol* symbol; Section* section; Offset value, size; };
    struct Reference { InputSection* source; std::size_t index; Section* dest; Offset addend; };
    bool initialized{};
    std::map<InputSection*, Section> sections;
    std::vector<Definition> symbols;
    std::vector<Reference> references;
};

} // namespace cross::linker
