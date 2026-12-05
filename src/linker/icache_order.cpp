// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/link.hpp"
#include "common/code_address.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <iomanip>
#include <limits>
#include <numeric>
#include <sstream>
#include <tuple>

namespace cross::linker {
namespace {

using Address = std::uint64_t;
constexpr auto none = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint32_t repeat_bit = 1U << 31;

bool executable(const InputSection& section) {
    return section.included() && section.output && section.alloc() && !section.nobits() &&
           !section.merged && section.size != 0 && (section.flags & elf::shf_execinstr) != 0;
}

using PieceKey = std::pair<std::string, std::uint32_t>;

std::uint64_t fingerprint(const InputSection& section) {
    // FNV-1a over the input bytes and the relocation recipes.
    std::uint64_t hash = 14695981039346656037ULL;
    const auto byte = [&](std::uint8_t value) { hash = (hash ^ value) * 1099511628211ULL; };
    const auto number = [&](std::uint64_t value) {
        for (unsigned i = 0; i < 64; i += 8) byte(static_cast<std::uint8_t>(value >> i));
    };
    number(section.flags);
    number(section.alignment);
    number(section.rela);
    number(section.data.size());
    for (const auto value : section.data) byte(value);
    number(section.relocations.size());
    for (const auto& relocation : section.relocations) {
        number(relocation.offset);
        number(relocation.type);
        number(relocation.symbol.value);
        number(static_cast<std::uint64_t>(relocation.addend));
        if (relocation.symbol.value >= section.file->symbols.size()) continue;
        const auto& symbol = section.file->symbols[relocation.symbol.value];
        number(symbol.shndx);
        number(symbol.value);
        number(symbol.type);
        number(symbol.binding);
        number(symbol.other);
        number(symbol.name.size());
        for (const auto c : symbol.name) byte(static_cast<std::uint8_t>(c));
    }
    return hash;
}

struct CapturePiece {
    Address start;
    Address end;
    std::uint32_t id;
};

struct Span {
    // Offsets within the input piece, or absolute capture addresses if fixed.
    Address start;
    Address end;
    std::uint32_t piece;
};

struct Trace {
    std::string name;
    std::vector<std::uint32_t> events;
    std::vector<std::span<const std::uint32_t>> sample() const {
        constexpr std::size_t windows = 8, window_size = 16384;
        if (events.size() <= windows * window_size) return {events};
        std::vector<std::span<const std::uint32_t>> result;
        for (std::size_t i = 0; i < windows; ++i) {
            auto begin = i * ((events.size() - window_size) / (windows - 1));
            while (begin != 0 && (events[begin] & repeat_bit) && events[begin] != none) --begin;
            result.push_back(std::span(events).subspan(begin, window_size));
        }
        return result;
    }
};

class Replay {
public:
    Replay(InstructionCache cache, std::vector<CapturePiece> pieces, Address bias)
        : cache_(cache), pieces_(std::move(pieces)), bias_(bias) {}

    bool read(const Options::CacheTrace& file, Diagnostics& diagnostics);
    std::vector<std::uint64_t> score(std::span<const Address> addresses, bool sample,
                                     std::vector<std::uint64_t>* conflicts = nullptr) const;
    [[nodiscard]] bool mapped() const { return mapped_; }

private:
    struct Access {
        Address first;
        Address last;
        std::uint32_t piece;
    };
    struct Entry {
        Address tag{};
        std::uint32_t owner{none};
    };
    template<bool Direct, bool Track>
    std::uint64_t count(std::span<const std::uint32_t> events, std::span<const std::uint32_t> indices,
                        std::span<const Access> accesses,
                        std::vector<std::uint64_t>* conflicts) const;

    std::uint32_t fetch(Address pc, unsigned words);

    InstructionCache cache_;
    std::vector<CapturePiece> pieces_;
    Address bias_;
    bool mapped_{};
    std::vector<Trace> traces_;
    std::vector<std::vector<Span>> fetches_;
    std::unordered_map<std::uint64_t, std::uint32_t> keys_;
};

std::uint32_t Replay::fetch(Address pc, unsigned words) {
    const auto [key, inserted] = keys_.try_emplace((pc << 16) | words,
                                                    static_cast<std::uint32_t>(fetches_.size()));
    if (!inserted) return key->second;
    auto& spans = fetches_.emplace_back();
    const auto end = pc + (words - 1) * 4;
    auto piece = std::ranges::upper_bound(pieces_, pc, {}, &CapturePiece::end);
    while (pc <= end) {
        if (piece == pieces_.end() || end < piece->start) {
            spans.push_back({pc, end, none});
            break;
        }
        if (pc < piece->start) {
            const auto next = pc + ((piece->start - pc + 3) / 4) * 4;
            spans.push_back({pc, next - 4, none});
            pc = next;
        }
        if (pc < piece->end && pc <= end) {
            const auto last = std::min(end, pc + ((piece->end - 1 - pc) / 4) * 4);
            spans.push_back({pc - piece->start, last - piece->start, piece->id});
            mapped_ = true;
            pc = last + 4;
        }
        ++piece;
    }
    return key->second;
}

bool Replay::read(const Options::CacheTrace& file, Diagnostics& diagnostics) {
    std::ifstream input(file.path, std::ios::binary);
    Trace trace{file.path.string(), {}};
    const auto fail = [&](std::string_view reason) {
        diagnostics.command_error("instruction cache trace '" + trace.name + "': " + std::string(reason));
        return false;
    };
    if (!input) return fail("cannot open capture");
    const auto word = [&](std::uint32_t& value) {
        std::array<unsigned char, 4> bytes{};
        if (!input.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) return false;
        value = 0;
        for (unsigned i = 0; i < bytes.size(); ++i) value |= std::uint32_t(bytes[i]) << (8 * i);
        return true;
    };
    std::uint32_t record, extra;
    bool fetched = false;
    while (word(record)) {
        if (file.runs) {
            if (!word(extra)) return fail("truncated fetch run");
            if ((record >> 29) != 4) continue;
            const auto pc = record & 0x1fffffff;
            const auto words = extra & 0xffff;
            const auto repeats = extra >> 16;
            if (!words || !repeats || pc % 4 || words > (0x20000000U - pc) / 4)
                return fail("invalid fetch run");
            trace.events.push_back(fetch(pc, words));
            if (repeats > 1) trace.events.push_back(repeat_bit | (repeats - 1));
            fetched = true;
        } else if ((record >> 30) == 0) {
            const auto first = (record >> 27) & 7, last = (record >> 24) & 7;
            if (last < first) return fail("invalid fetch span");
            trace.events.push_back(fetch(((record & 0xffffff) << 5) + first * 4, last - first + 1));
            fetched = true;
        } else if ((record >> 25) == 127) {
            if (!word(extra)) return fail("truncated frame marker");
        } else if ((record >> 30) == 3 && ((record >> 25) & 31) < 8) {
            // The capture records I-cache maintenance as a history boundary.
            if (trace.events.empty() || trace.events.back() != none) trace.events.push_back(none);
        }
    }
    if (!input.eof() || input.gcount()) return fail("truncated capture record");
    if (!fetched) return fail("no instruction fetches");
    traces_.push_back(std::move(trace));
    return true;
}

template<bool Direct, bool Track>
std::uint64_t Replay::count(std::span<const std::uint32_t> events, std::span<const std::uint32_t> indices,
                            std::span<const Access> accesses,
                            std::vector<std::uint64_t>* conflicts) const {
    const auto sets = cache_.size / cache_.line / cache_.ways;
    const auto ways = Direct ? 1 : cache_.ways;
    const auto set_mask = std::has_single_bit(sets) ? sets - 1 : 0;
    const bool fifo = cache_.replacement == InstructionCache::Replacement::Fifo;
    std::vector<Entry> entries(sets * ways);
    std::uint64_t misses = 0;
    std::uint32_t previous = none;
    const auto fetch = [&](std::uint32_t index) {
        for (auto access = accesses.begin() + indices[index]; access->first != 0; ++access) {
            for (auto tag = access->first; tag <= access->last; ++tag) {
                const auto line = tag - 1;
                const auto set = set_mask ? line & set_mask : line % sets;
                auto* base = entries.data() + set * ways;
                const auto cached = Direct ? (base->tag == tag ? base : base + 1) :
                    std::find_if(base, base + ways, [&](const Entry& entry) { return entry.tag == tag; });
                if (cached == base + ways) {
                    ++misses;
                    if constexpr (Track) {
                        const auto victim = base[ways - 1].owner;
                        if (victim != access->piece && base[ways - 1].tag) {
                            if (access->piece != none) ++(*conflicts)[access->piece];
                            if (victim != none) ++(*conflicts)[victim];
                        }
                    }
                    if constexpr (!Direct) std::move_backward(base, base + ways - 1, base + ways);
                    *base = {tag, Track ? access->piece : none};
                } else if constexpr (!Direct) {
                    if (!fifo) {
                        const auto entry = *cached;
                        std::move_backward(base, cached, cached + 1);
                        *base = entry;
                    }
                }
            }
        }
    };
    for (const auto event : events) {
        if (!(event & repeat_bit)) {
            previous = event;
            fetch(event);
        } else if (event == none) {
            std::ranges::fill(entries, Entry{});
            previous = none;
        } else if (previous != none) {
            for (auto repeats = event & ~repeat_bit; repeats != 0; --repeats) fetch(previous);
        }
    }
    return misses;
}

std::vector<std::uint64_t> Replay::score(std::span<const Address> addresses, bool sample,
                                        std::vector<std::uint64_t>* conflicts) const {
    std::vector<Access> accesses;
    std::vector<std::uint32_t> indices;
    for (const auto& fetch : fetches_) {
        indices.push_back(static_cast<std::uint32_t>(accesses.size()));
        for (const auto& span : fetch) {
            const auto base = span.piece == none ? 0 : addresses[span.piece] - bias_;
            accesses.push_back({(base + span.start) / cache_.line + 1,
                                (base + span.end) / cache_.line + 1, span.piece});
        }
        accesses.push_back({0, 0, none});
    }
    const auto count_events = [&](std::span<const std::uint32_t> events) {
        if (cache_.ways == 1)
            return conflicts ? count<true, true>(events, indices, accesses, conflicts)
                             : count<true, false>(events, indices, accesses, nullptr);
        return conflicts ? count<false, true>(events, indices, accesses, conflicts)
                         : count<false, false>(events, indices, accesses, nullptr);
    };
    std::vector<std::uint64_t> misses;
    for (const auto& trace : traces_) {
        misses.push_back(0);
        const auto windows = sample ? trace.sample() : std::vector<std::span<const std::uint32_t>>{trace.events};
        for (const auto window : windows) misses.back() += count_events(window);
    }
    return misses;
}

std::uint64_t total(const std::vector<std::uint64_t>& scores) {
    return std::accumulate(scores.begin(), scores.end(), std::uint64_t{0});
}

struct Run {
    Placement::Item* item;
    std::size_t first;
    std::size_t last;
};

struct Move {
    Run run;
    std::size_t first;
    std::vector<InputSection*> order;
    std::vector<Address> addresses;
    std::uint64_t estimate{};
};

} // namespace

bool Link::write_icache_map() {
    const auto& path = *options_.print_icache_map;
    if (const auto destination = file_identity(path)) {
        if (std::ranges::any_of(files_, [&](const auto& file) { return file_identity(file->path) == destination; }) ||
            (options_.script && file_identity(*options_.script) == destination)) {
            diagnostics_.command_error("instruction cache map would overwrite an input file");
            return false;
        }
    }
    std::ofstream out(path);
    out << "icache-map 1 0\n" << std::hex;
    for (const auto& file : files_) {
        for (std::uint32_t index = 0; index < file->sections.size(); ++index) {
            const auto* section = file->sections[index].get();
            if (!section || !executable(*section)) continue;
            out << address(*section) << ' ' << section->size << ' ' << fingerprint(*section) << ' ' << index << ' '
                << std::quoted(file->name()) << ' ' << std::quoted(section->name) << '\n';
        }
    }
    if (out) return true;
    diagnostics_.command_error("cannot write instruction cache map '" + path.string() + "'");
    return false;
}

bool Link::refine_icache_order(bool has_thunks) {
    std::optional<InstructionCache> cache;
    if (options_.instruction_cache && !options_.instruction_cache(object_.machine, cache, diagnostics_)) return false;
    if (!cache || cache->unified || (cache->ways > 1 && cache->replacement == InstructionCache::Replacement::Unknown) ||
        cache->size / cache->line > (1U << 20)) {
        diagnostics_.command_error("--icache-trace requires a CPU with a modeled direct-mapped, LRU or FIFO instruction cache");
        return false;
    }

    std::map<PieceKey, InputSection*> sections;
    for (const auto& file : files_) {
        for (std::uint32_t index = 0; index < file->sections.size(); ++index) {
            auto* section = file->sections[index].get();
            if (section && executable(*section)) {
                auto [it, inserted] = sections.try_emplace({file->name(), index}, section);
                if (!inserted) it->second = nullptr;
            }
        }
    }

    const auto& map_path = *options_.icache_map;
    std::ifstream input(map_path);
    std::string line, version;
    Address bias;
    const auto fail = [&](std::string_view reason) {
        diagnostics_.command_error("instruction cache map '" + map_path.string() + "': " + std::string(reason));
        return false;
    };
    if (!input) return fail("cannot open section map");
    std::getline(input, line);
    std::istringstream header(line);
    if (!(header >> version >> line >> std::hex >> bias) || version != "icache-map" || line != "1" ||
        !(header >> std::ws).eof() || bias % cache->line)
        return fail("expected icache-map 1 and a line-aligned hexadecimal address bias");
    std::vector<CapturePiece> captured;
    std::vector<Address> addresses;
    std::unordered_map<const InputSection*, std::uint32_t> ids;
    while (std::getline(input, line)) {
        Address old, size, hash;
        std::uint32_t index;
        std::string file, name;
        std::istringstream row(line);
        if (!(row >> std::hex >> old >> size >> hash >> index >> std::quoted(file) >> std::quoted(name)) ||
            !(row >> std::ws).eof() || old < bias || !size || size > UINT64_MAX - old)
            return fail("invalid section record");
        const auto found = sections.find({file, index});
        auto* section = found == sections.end() ? nullptr : found->second;
        if (!section || section->name != name || section->size != size || address(*section) < bias ||
            fingerprint(*section) != hash || !ids.emplace(section, addresses.size()).second)
            return fail("missing, ambiguous or changed section '" + name + "' in '" + file + "'");
        captured.push_back({old - bias, old - bias + size, static_cast<std::uint32_t>(addresses.size())});
        addresses.push_back(address(*section));
    }
    if (!input.eof() || captured.empty()) return fail("empty or unreadable section map");
    std::ranges::sort(captured, {}, &CapturePiece::start);
    for (std::size_t i = 1; i < captured.size(); ++i)
        if (captured[i - 1].end > captured[i].start) return fail("overlapping captured code sections");

    Replay replay(*cache, std::move(captured), bias);
    for (const auto& trace : options_.icache_traces)
        if (!replay.read(trace, diagnostics_)) return false;
    if (!replay.mapped()) return fail("no captured fetch falls inside a mapped section");

    std::unordered_set<const InputSection*> pinned(source_roots_.begin(), source_roots_.end());
    std::vector<std::pair<const Symbol*, Address>> exported_values;
    for (const auto& symbol : symbols_) {
        if (!symbol.defined() || !(symbol.forced_undefined || exports_to_scope_)) continue;
        if (symbol.section) pinned.insert(symbol.section);
        else if (exports_to_scope_ && symbol.script) exported_values.emplace_back(&symbol, symbol.value);
    }
    const auto entry = options_.entry.value_or(script_.entry.value_or(default_entry_symbol));
    if (const auto* symbol = find(entry); symbol && symbol->section) pinned.insert(symbol->section);
    std::vector<std::pair<const InputSection*, Address>> fixed_addresses;
    for (const auto* section : included_sections())
        if (section->output && !ids.contains(section)) fixed_addresses.emplace_back(section, address(*section));
    std::vector<Run> runs;
    for (const auto& placement : placements_) {
        const auto* statement = placement->statement;
        if (has_thunks || !placement->emitted || (statement && (statement->subalign ||
            statement->overlay != script::OutputSection::Overlay::None))) continue;
        for (auto& item : placement->items) {
            const auto* pattern = std::get_if<script::InputPattern>(item.item);
            if (!pattern || pattern->keep || pattern->sort_files ||
                pattern->sort != script::InputPattern::Sort::None || item.order_end) continue;
            const auto movable = [&](const InputSection* section) {
                return ids.contains(section) && !pinned.contains(section) &&
                       (section->flags & (elf::shf_link_order | elf::shf_write)) == 0;
            };
            std::size_t begin = 0;
            for (std::size_t i = 0; i <= item.sections.size(); ++i) {
                if (i < item.sections.size() && movable(item.sections[i])) continue;
                if (i - begin > 1) runs.push_back({&item, begin, i});
                begin = i + 1;
            }
        }
    }

    const auto extents = [&] {
        std::vector<std::tuple<Address, Address, Address>> bounds;
        for (const auto& output : outputs_) bounds.emplace_back(output->address, output->load_address, output->size);
        return bounds;
    };
    const auto fixed_extents = extents();
    const auto segment_count = segments_.size();
    auto scores = replay.score(addresses, false);
    const auto before = scores;
    unsigned accepted = 0;
    for (; accepted < 8 && !runs.empty(); ++accepted) {
        std::vector<std::uint64_t> conflicts(addresses.size());
        const auto estimate = total(replay.score(addresses, true, &conflicts));
        std::vector<std::tuple<std::uint64_t, std::size_t, std::size_t>> hot;
        for (std::size_t r = 0; r < runs.size(); ++r)
            for (auto i = runs[r].first; i < runs[r].last; ++i)
                if (const auto weight = conflicts[ids.at(runs[r].item->sections[i])])
                    hot.emplace_back(weight, r, i);
        std::ranges::stable_sort(hot, std::greater<>{}, [](const auto& item) { return std::get<0>(item); });
        if (hot.size() > 12) hot.resize(12);

        std::vector<Move> candidates;
        std::set<std::tuple<std::size_t, std::size_t, std::size_t, unsigned>> proposed;
        for (const auto& [weight, r, pivot] : hot) {
            const auto run = runs[r];
            const auto& order = run.item->sections;
            for (const auto distance : {-16, -8, -4, -2, -1, 1, 2, 4, 8, 16}) {
                const auto peer = static_cast<std::ptrdiff_t>(pivot) + distance;
                if (peer < static_cast<std::ptrdiff_t>(run.first) ||
                    peer >= static_cast<std::ptrdiff_t>(run.last)) continue;
                const auto first = std::min(pivot, static_cast<std::size_t>(peer));
                const auto last = std::max(pivot, static_cast<std::size_t>(peer));
                for (unsigned kind = 0; kind < (last - first == 1 ? 1U : 3U); ++kind) {
                    if (!proposed.emplace(r, first, last, kind).second) continue;
                    const auto subsequence = std::span(order).subspan(first, last - first + 1);
                    Move move{run, first, {subsequence.begin(), subsequence.end()}, addresses, 0};
                    if (kind == 0) std::swap(move.order.front(), move.order.back());
                    else if (kind == 1) std::rotate(move.order.begin(), move.order.begin() + 1, move.order.end());
                    else std::rotate(move.order.begin(), move.order.end() - 1, move.order.end());
                    auto at = order[first]->output->address + run.item->offset;
                    for (auto preceding = first; preceding != 0; ) {
                        const auto* section = order[--preceding];
                        if (!section->included() || (section->merged && section->merged != section)) continue;
                        at = address(*section) + section->size;
                        break;
                    }
                    const auto end = address(*order[last]) + order[last]->size;
                    for (auto* section : move.order) {
                        const auto remainder = at % section->alignment;
                        const auto padding = remainder ? section->alignment - remainder : 0;
                        if (at > end || padding > end - at || section->size > end - at - padding) {
                            at = 0;
                            break;
                        }
                        at += padding;
                        move.addresses[ids.at(section)] = at;
                        at += section->size;
                    }
                    if (at != end || move.addresses == addresses) continue;
                    move.estimate = total(replay.score(move.addresses, true));
                    if (move.estimate < estimate) candidates.push_back(std::move(move));
                }
            }
        }
        std::ranges::stable_sort(candidates, {}, &Move::estimate);
        bool improved = false;
        for (std::size_t i = 0; i < std::min<std::size_t>(candidates.size(), 4); ++i) {
            auto& move = candidates[i];
            auto next = replay.score(move.addresses, false);
            if (total(next) >= total(scores)) continue;
            auto start = std::span(move.run.item->sections).subspan(move.first).begin();
            std::swap_ranges(move.order.begin(), move.order.end(), start);
            const bool valid = diagnostics_.probe([&] {
                if (!layout() || extents() != fixed_extents || !build_segments() ||
                    segments_.size() != segment_count || !check_cross_references())
                    return false;
                for (const auto& [section, id] : ids)
                    if (!section->output || address(*section) != move.addresses[id]) return false;
                for (const auto& [section, initial] : fixed_addresses)
                    if (!section->output || address(*section) != initial) return false;
                for (const auto& [symbol, initial] : exported_values)
                    if (symbol->value != initial) return false;
                return write_contents() && (!options_.fatal_warnings || !diagnostics_.warnings());
            });
            if (valid) {
                addresses = std::move(move.addresses);
                scores = std::move(next);
                improved = true;
                break;
            }
            std::swap_ranges(move.order.begin(), move.order.end(), start);
            if (!layout() || !build_segments()) return false;
        }
        if (!improved) break;
    }
    diagnostics_.command_note("instruction cache replay accepted " + std::to_string(accepted) +
                              " moves (" + std::to_string(total(before)) + " -> " +
                              std::to_string(total(scores)) + " misses)");
    for (std::size_t i = 0; i < scores.size(); ++i) {
        diagnostics_.command_note(options_.icache_traces[i].path.string() + " (" + std::to_string(before[i]) +
                                  " -> " + std::to_string(scores[i]) + " misses)");
    }
    return true;
}

} // namespace cross::linker
