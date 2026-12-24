// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/link.hpp"
#include "linker/cache_placement.hpp"
#include "common/code_address.hpp"
#include "common/compression.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <numeric>
#include <ranges>
#include <sstream>

namespace cross::linker {
namespace {

using Address = std::uint64_t;
constexpr auto none = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint32_t repeat_bit = 1U << 31;

bool allocated(const InputSection& section) {
    return section.included() && section.output && section.alloc();
}

bool code(const InputSection& section) {
    return (section.flags & elf::shf_execinstr) != 0;
}

// Captures number the first 512 MiB of physical memory. A processor that
// maps this memory in several segments, as MIPS does, runs an image at
// addresses that differ above these bits.
constexpr Address captured_memory = Address{1} << 29;

Address captured(Address address) { return address % captured_memory; }

// An input section of an earlier link: `copy` counts the equally named
// ones before it in its file.
struct SectionPlace {
    Address address{};
    Address size{};
    Address hash{};
    Address visits{};
    std::uint32_t copy{};
    std::string file;
    std::string name;
};

struct NamedPlace {
    Address address{};
    Address size{};
    std::string name;
};

template<typename Visit>
void each_section(std::span<const std::unique_ptr<InputFile>> files, Visit&& visit) {
    for (const auto& file : files) {
        std::unordered_map<std::string_view, std::uint32_t> copies;
        for (const auto& section : file->sections) {
            if (!section) continue;
            const auto copy = copies[section->name]++;
            if (allocated(*section)) visit(*section, copy);
        }
    }
}

std::uint64_t fingerprint(const InputSection& section) {
    if (!code(section)) return 0;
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
    Address offset{};
};

struct Span {
    // Offsets within the input piece, or absolute capture addresses if fixed.
    Address start;
    Address end;
    std::uint32_t piece;
    enum Operation { Visit, Clear, Invalidate, Fill } operation{Visit};
};

struct Trace {
    std::vector<std::uint32_t> events;
    unsigned frames{};
};

class Replay {
public:
    Replay(CacheGeometry cache, std::span<const CapturePiece> pieces, bool data)
        : cache_(cache), pieces_(pieces), data_(data) {}

    static bool read(const Options::CacheTrace& file, Diagnostics& diagnostics, Replay* instruction, Replay* data);
    std::vector<std::uint64_t> score(std::span<const Address> addresses) const;
    std::vector<cache::Window> sample(std::span<const Address> addresses, std::span<const std::uint32_t> units) const;
    // Adds the number of visits to each piece.
    void count_visits(std::span<std::uint64_t> visits) const;

private:
    struct Access {
        Address first;
        Address last;
        Span::Operation operation{Span::Visit};
    };
    template<bool Direct>
    std::uint64_t count(std::span<const std::uint32_t> events, std::span<const std::uint32_t> indices,
                        std::span<const Access> accesses) const;

    std::uint32_t fetch(Address pc, unsigned count, Span::Operation operation = Span::Visit);

    CacheGeometry cache_;
    std::span<const CapturePiece> pieces_;
    bool data_;
    std::vector<Trace> traces_;
    std::vector<std::vector<Span>> fetches_;
    std::unordered_map<std::uint64_t, std::uint32_t> keys_;
};

std::uint32_t Replay::fetch(Address pc, unsigned count, Span::Operation operation) {
    const auto [key, inserted] = keys_.try_emplace((pc << 18) | (count << 2) | operation,
                                                    static_cast<std::uint32_t>(fetches_.size()));
    if (!inserted) return key->second;
    auto& spans = fetches_.emplace_back();
    const auto step = data_ ? std::max(1U, count - 1) : 4U;
    const auto end = pc + (data_ ? count - 1 : (count - 1) * 4);
    auto piece = std::ranges::upper_bound(pieces_, pc, {}, &CapturePiece::end);
    while (pc <= end) {
        if (piece == pieces_.end() || end < piece->start) {
            spans.push_back({pc, end, none, operation});
            break;
        }
        if (pc < piece->start) {
            const auto next = pc + ((piece->start - pc + step - 1) / step) * step;
            spans.push_back({pc, next - step, none, operation});
            pc = next;
        }
        if (pc < piece->end && pc <= end) {
            const auto last = std::min(end, pc + ((piece->end - 1 - pc) / step) * step);
            spans.push_back({piece->offset + pc - piece->start, piece->offset + last - piece->start,
                             piece->id, operation});
            pc = last + step;
        }
        ++piece;
    }
    return key->second;
}

bool Replay::read(const Options::CacheTrace& file, Diagnostics& diagnostics, Replay* instruction, Replay* data) {
    const auto input = read_input_file(file.path, "cache trace", diagnostics);
    if (!input) return false;
    const auto fail = [&](std::string_view reason) {
        diagnostics.command_error("cache trace '" + file.path.string() + "': " + std::string(reason));
        return false;
    };
    std::size_t at = 0;
    const auto word = [&](std::uint32_t& value) {
        if (input->size() - at < 4) return false;
        value = 0;
        for (unsigned i = 0; i < 4; ++i) value |= std::uint32_t(static_cast<unsigned char>((*input)[at++])) << (8 * i);
        return true;
    };
    std::uint32_t record, extra;
    Trace code_trace, data_trace;
    // Repeated line records are common. Cache their decoded event numbers.
    struct Decoded {
        std::uint32_t record{none};
        std::uint32_t event{};
    };
    std::vector<Decoded> recent(std::size_t{1} << 20);
    const auto visit = [&](Replay* replay, Trace& trace, std::uint32_t at_byte, unsigned length) {
        if (!replay) return;
        auto& entry = recent[(record * 2654435769U) >> 12];
        if (entry.record != record) entry = {record, replay->fetch(at_byte, length)};
        trace.events.push_back(entry.event);
    };
    bool visited = false;
    while (word(record)) {
        if (file.runs) {
            if (!word(extra)) return fail("truncated fetch run");
            if ((record >> 29) != 4) continue;
            const auto pc = record & 0x1fffffff;
            const auto words = extra & 0xffff;
            const auto repeats = extra >> 16;
            if (!words || !repeats || pc % 4 || words > (0x20000000U - pc) / 4)
                return fail("invalid fetch run");
            visited = true;
            if (!instruction) continue;
            code_trace.events.push_back(instruction->fetch(pc, words));
            if (repeats > 1) code_trace.events.push_back(repeat_bit | (repeats - 1));
        } else if ((record >> 30) == 0) {
            const auto first = (record >> 27) & 7, last = (record >> 24) & 7;
            if (last < first) return fail("invalid fetch span");
            visited = true;
            visit(instruction, code_trace, ((record & 0xffffff) << 5) + first * 4, last - first + 1);
        } else if ((record >> 30) != 3) {
            const auto lo = (record >> 26) & 15, hi = (record >> 22) & 15;
            if (hi < lo) return fail("invalid data span");
            visited = true;
            visit(data, data_trace, ((record & 0x3fffff) << 4) + lo, hi - lo + 1);
        } else if ((record >> 25) == 127) {
            if (!word(extra)) return fail("truncated frame marker");
            ++code_trace.frames;
            ++data_trace.frames;
        } else if (((record >> 25) & 3) < 2) {
            const bool is_data = record & (1 << 25);
            auto* replay = is_data ? data : instruction;
            if (!replay) continue;
            const auto op = (record >> 27) & 7;
            Span::Operation operation;
            if (op == 0 || op == 2) operation = Span::Clear;
            else if (op == (is_data ? 3U : 5U)) operation = Span::Fill;
            else if (op == 4 || (is_data && op == 5)) operation = Span::Invalidate;
            else continue;
            auto& trace = is_data ? data_trace : code_trace;
            trace.events.push_back(replay->fetch((record & 0x3fffff) << 4, 1, operation));
        }
    }
    if (at != input->size()) return fail("truncated capture record");
    if (!visited) return fail("no cache visits");
    if (instruction) instruction->traces_.push_back(std::move(code_trace));
    if (data) data->traces_.push_back(std::move(data_trace));
    return true;
}

template<bool Direct>
std::uint64_t Replay::count(std::span<const std::uint32_t> events, std::span<const std::uint32_t> indices,
                            std::span<const Access> accesses) const {
    const auto sets = cache_.size / cache_.line / cache_.ways;
    const auto ways = Direct ? 1 : cache_.ways;
    const auto set_mask = std::has_single_bit(sets) ? sets - 1 : 0;
    const bool fifo = cache_.replacement == CacheGeometry::Replacement::Fifo;
    std::vector<Address> entries(sets * ways);
    std::uint64_t misses = 0;
    std::uint32_t previous = none;
    const auto fetch = [&](std::uint32_t index) {
        for (auto access = accesses.begin() + indices[index]; access->first != 0; ++access) {
            for (auto tag = access->first; tag <= access->last; ++tag) {
                const auto line = tag - 1;
                const auto set = set_mask ? line & set_mask : line % sets;
                auto* base = entries.data() + set * ways;
                const auto cached = Direct ? (*base == tag ? base : base + 1) : std::find(base, base + ways, tag);
                if (access->operation == Span::Clear) {
                    std::fill_n(base, ways, 0);
                } else if (access->operation == Span::Invalidate) {
                    if (cached != base + ways) {
                        std::move(cached + 1, base + ways, cached);
                        base[ways - 1] = {};
                    }
                } else if (cached == base + ways) {
                    if (access->operation == Span::Visit) ++misses;
                    if constexpr (!Direct) std::move_backward(base, base + ways - 1, base + ways);
                    *base = tag;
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
        } else if (previous != none) {
            for (auto repeats = event & ~repeat_bit; repeats != 0; --repeats) fetch(previous);
        }
    }
    return misses;
}

std::vector<std::uint64_t> Replay::score(std::span<const Address> addresses) const {
    std::vector<Access> accesses;
    std::vector<std::uint32_t> indices;
    for (const auto& fetch : fetches_) {
        indices.push_back(static_cast<std::uint32_t>(accesses.size()));
        for (const auto& span : fetch) {
            const auto base = span.piece == none ? 0 : captured(addresses[span.piece]);
            accesses.push_back({(base + span.start) / cache_.line + 1,
                                (base + span.end) / cache_.line + 1, span.operation});
            if (data_ && accesses.back().last > accesses.back().first + 1) {
                auto high = accesses.back();
                accesses.back().last = high.first;
                high.first = high.last;
                accesses.push_back(high);
            }
        }
        accesses.push_back({0, 0});
    }
    std::vector<std::uint64_t> misses;
    for (const auto& trace : traces_) {
        misses.push_back(cache_.ways == 1 ? count<true>(trace.events, indices, accesses)
                                          : count<false>(trace.events, indices, accesses));
    }
    return misses;
}

void Replay::count_visits(std::span<std::uint64_t> visits) const {
    std::vector<std::uint64_t> counts(fetches_.size());
    for (const auto& trace : traces_) {
        std::uint32_t previous = none;
        for (const auto event : trace.events) {
            if (!(event & repeat_bit)) ++counts[previous = event];
            else if (previous != none) counts[previous] += event & ~repeat_bit;
        }
    }
    for (std::size_t i = 0; i < counts.size(); ++i) {
        for (const auto& span : fetches_[i])
            if (span.operation == Span::Visit && span.piece != none) visits[span.piece] += counts[i];
    }
}

std::uint64_t total(const std::vector<std::uint64_t>& scores) {
    return std::accumulate(scores.begin(), scores.end(), std::uint64_t{0});
}

std::vector<cache::Window> Replay::sample(std::span<const Address> addresses,
                                          std::span<const std::uint32_t> units) const {
    std::vector<cache::Window> result;
    // A data record can name two separate units.
    const std::size_t windows = cache_.ways > 1 ? 4 : data_ ? 96 : 192;
    constexpr std::size_t length = 8192;
    for (const auto& trace : traces_) {
        const auto n = trace.events.size();
        const auto parts = n > windows * length ? windows : 1;
        const auto width = parts == 1 ? n : length;
        for (std::size_t j = 0; j < parts; ++j) {
            auto begin = parts == 1 ? 0 : j * (n - width) / (parts - 1);
            if (begin && (trace.events[begin] & repeat_bit)) --begin;
            auto& window = result.emplace_back();
            if (trace.frames) window.weight = static_cast<double>(trace.frames) / static_cast<double>(parts);
            auto& visits = window.visits;
            std::size_t previous = 0;
            for (auto event : std::span(trace.events).subspan(begin, width)) {
                if (event & repeat_bit) {
                    const auto last = visits.size();
                    for (auto repeat = event & ~repeat_bit; repeat && visits.size() < length * 4; --repeat)
                        for (auto k = previous; k < last; ++k) visits.push_back(visits[k]);
                    continue;
                }
                previous = visits.size();
                for (const auto& span : fetches_[event]) {
                    if (span.operation != Span::Visit) continue;
                    const auto unit = span.piece == none ? cache::fixed : units[span.piece];
                    const auto base = unit != cache::fixed || span.piece == none ? 0 : captured(addresses[span.piece]);
                    const auto first = base + span.start;
                    const auto last = base + span.end;
                    visits.push_back({first, unit});
                    if (data_) {
                        if (first / cache_.line != last / cache_.line) visits.push_back({last, unit});
                    } else {
                        for (auto l = first / cache_.line + 1; l <= last / cache_.line; ++l)
                            visits.push_back({l * cache_.line, unit});
                    }
                }
                if (visits.size() >= length * 4) break;
            }
        }
    }
    return result;
}

std::string file_name(const std::string& path) {
    return path.substr(path.find_last_of('/', path.find('(')) + 1);
}

} // namespace

struct CacheMap {
    std::vector<SectionPlace> sections;
    std::vector<NamedPlace> outputs;
    std::vector<NamedPlace> symbols;
    // The section of this link that each recorded one names, if any.
    std::vector<InputSection*> found;
};

namespace {

std::optional<CacheMap> read_cache_map(const std::filesystem::path& path, Diagnostics& diagnostics) {
    const auto text = read_input_file(path, "cache map", diagnostics);
    if (!text) return std::nullopt;
    const auto fail = [&](std::string_view reason) {
        diagnostics.command_error("cache map '" + path.string() + "': " + std::string(reason));
        return std::nullopt;
    };
    CacheMap map;
    std::istringstream input(*text);
    std::string line;
    if (!std::getline(input, line) || line != "cache-map 1") return fail("expected cache-map 1");
    while (std::getline(input, line)) {
        std::istringstream row(line);
        row >> std::hex;
        bool valid;
        if (line.starts_with("@ ")) {
            auto& output = map.outputs.emplace_back();
            row.ignore();
            valid = (row >> output.address >> output.size >> std::quoted(output.name)) && output.size;
        } else if (line.starts_with("= ")) {
            auto& symbol = map.symbols.emplace_back();
            row.ignore();
            valid = static_cast<bool>(row >> symbol.address >> std::quoted(symbol.name));
        } else {
            auto& place = map.sections.emplace_back();
            valid = (row >> place.address >> place.size >> place.hash >> place.visits >> place.copy >>
                     std::quoted(place.file) >> std::quoted(place.name)) && place.size <= UINT64_MAX - place.address;
        }
        if (!valid || !(row >> std::ws).eof()) return fail("invalid record '" + line + "'");
    }
    return map;
}

// The input patterns whose sections may take any order.
bool reorders(const Placement& placement) {
    const auto* statement = placement.statement;
    return placement.emitted && placement.output && statement && !statement->subalign &&
           statement->overlay == script::OutputSection::Overlay::None;
}

bool reorders(const Placement::Item& item) {
    const auto* pattern = item.item ? std::get_if<script::InputPattern>(item.item) : nullptr;
    return pattern && !pattern->keep && !pattern->sort_files && pattern->sort == script::InputPattern::Sort::None;
}

bool reorders(const InputSection& section) {
    return section.size && !section.first && (!section.merged || section.merged == &section) &&
           !(section.flags & elf::shf_link_order);
}

} // namespace

bool CaptureFile::names(std::string_view section) const {
    return std::ranges::any_of(images, [&](const std::string& image) {
        return section.starts_with(image) && (section.size() == image.size() || section[image.size()] == '.');
    });
}

// The places of this link.
CacheMap Link::cache_map() const {
    CacheMap map;
    for (const auto& output : outputs_)
        if (output->alloc() && output->size) map.outputs.push_back({output->address, output->size, output->name});
    for (const auto& symbol : symbols_)
        if (symbol.script && symbol.defined() && symbol.output && symbol.output->alloc())
            map.symbols.push_back({symbol.value, 0, symbol.name});
    each_section(files_, [&](InputSection& section, std::uint32_t copy) {
        if (!section.size) return;
        const auto visits = cache_visits_.find(&section);
        map.sections.push_back({address(section), section.size, fingerprint(section),
            visits == cache_visits_.end() ? 0 : visits->second, copy, section.file->name(), section.name});
        map.found.push_back(&section);
    });
    return map;
}

bool Link::write_cache_map() {
    const auto& path = *options_.print_cache_map;
    if (const auto destination = file_identity(path)) {
        if (std::ranges::any_of(files_, [&](const auto& file) { return file_identity(file->path) == destination; }) ||
            (options_.script && file_identity(*options_.script) == destination)) {
            diagnostics_.command_error("cache map would overwrite an input file");
            return false;
        }
    }
    const auto map = cache_map();
    std::ofstream out(path);
    out << "cache-map 1\n" << std::hex;
    for (const auto& output : map.outputs)
        out << "@ " << output.address << ' ' << output.size << ' ' << std::quoted(output.name) << '\n';
    for (const auto& symbol : map.symbols) out << "= " << symbol.address << ' ' << std::quoted(symbol.name) << '\n';
    for (const auto& place : map.sections)
        out << place.address << ' ' << place.size << ' ' << place.hash << ' ' << place.visits << ' ' << place.copy << ' '
            << std::quoted(place.file) << ' ' << std::quoted(place.name) << '\n';
    if (out.flush()) return true;
    diagnostics_.command_error("cannot write cache map '" + path.string() + "'");
    return false;
}

bool Link::apply_cache_map(bool has_thunks) {
    // Without a map, the captures come from this link without them.
    auto map = options_.cache_map ? read_cache_map(*options_.cache_map, diagnostics_) : std::optional(cache_map());
    if (!map) return false;
    std::array<std::optional<CacheGeometry>, 2> caches;
    for (unsigned kind = 0; kind < 2; ++kind) {
        const auto& lookup = kind ? options_.data_cache : options_.instruction_cache;
        auto& cache = caches[kind];
        if (lookup && !lookup(object_.machine, cache, diagnostics_)) return false;
        if (cache && (cache->unified || (cache->ways > 1 &&
            cache->replacement == CacheGeometry::Replacement::Unknown) || cache->size / cache->line > (1U << 20)))
            cache.reset();
    }

    if (!options_.cache_map) return place_for_caches(*map, caches, has_thunks);

    // A build in another directory names the same files, and an ambiguous
    // name finds nothing.
    using Key = std::tuple<std::string, std::string, std::uint32_t>;
    std::map<Key, InputSection*> by_path, by_name;
    std::set<std::string> paths;
    each_section(files_, [&](InputSection& section, std::uint32_t copy) {
        const auto path = section.file->name();
        paths.insert(path);
        for (auto [sections, name] : {std::pair{&by_path, path}, std::pair{&by_name, file_name(path)}}) {
            const auto [it, added] = sections->try_emplace({name, section.name, copy}, &section);
            if (!added) it->second = nullptr;
        }
    });
    for (const auto& place : map->sections) {
        const bool known = paths.contains(place.file);
        const auto& sections = known ? by_path : by_name;
        const auto it = sections.find({known ? place.file : file_name(place.file), place.name, place.copy});
        map->found.push_back(it == sections.end() ? nullptr : it->second);
    }
    if (!options_.cache_traces.empty()) return place_for_caches(*map, caches, has_thunks);
    // Thunks belong to the order they were inserted for.
    return has_thunks || keep_places(*map, caches);
}

// Gives the sections of a map without traces their recorded places, one
// input description after the other, because each can move the next.
bool Link::keep_places(const CacheMap& map, std::span<const std::optional<CacheGeometry>, 2> caches) {
    std::unordered_map<const InputSection*, const SectionPlace*> places;
    std::vector<Address> visits;
    for (std::size_t i = 0; i < map.sections.size(); ++i) {
        const auto& place = map.sections[i];
        visits.push_back(place.visits);
        if (!map.found[i]) continue;
        places.emplace(map.found[i], &place);
        cache_visits_[map.found[i]] = place.visits;
    }
    // The last thousandth of the visits doesn't hold on to its places.
    std::ranges::sort(visits);
    Address rare = 0, spent = std::accumulate(visits.begin(), visits.end(), Address{}) / 1000;
    for (const auto count : visits) {
        if (count > spent) break;
        spent -= count;
        rare = count;
    }
    // Where the sections of each output were.
    std::unordered_map<const OutputSection*, std::vector<std::pair<Address, Address>>> recorded;
    for (const auto& [section, place] : places)
        if (section->output) recorded[section->output].emplace_back(place->address, place->address + place->size);
    // The room that was open in front of the sections of a description, or
    // behind them in an output that ends at an address.
    const auto opening = [&](const OutputSection* output, Address low, Address high, bool down) -> Address {
        const auto old = std::ranges::find(map.outputs, output->name, &NamedPlace::name);
        if (old == map.outputs.end()) return 0;
        auto edge = down ? old->address + old->size : old->address;
        for (const auto& [from, to] : recorded[output]) {
            if (down && from >= high) edge = std::min(edge, from);
            if (!down && to <= low) edge = std::max(edge, to);
        }
        if (down) return edge > high ? edge - high : 0;
        return edge < low ? low - edge : 0;
    };
    std::vector<std::pair<Placement::Item*, std::vector<InputSection*>>> changed;
    const auto undo = [&](std::size_t kept) {
        for (; changed.size() > kept; changed.pop_back()) {
            auto& [item, sections] = changed.back();
            item->sections = std::move(sections);
            item->order_slots.clear();
            item->order_end.reset();
        }
        return layout() && build_segments();
    };
    const auto sound = [&] {
        return check_cross_references() && write_contents() && (!options_.fatal_warnings || !diagnostics_.warnings());
    };
    std::vector<std::string> notes;
    // Applies the map to one description after the other. A thorough attempt
    // runs the checks of the whole link for each.
    const auto apply = [&](bool thorough) {
        for (const auto& placement : placements_) {
            if (!reorders(*placement)) continue;
            const auto* output = placement->output;
            const auto end_at = placement->end_at;
            std::vector<Placement::Item*> items;
            for (auto& item : placement->items) if (reorders(item) && !item.order_end) items.push_back(&item);
            if (end_at) std::ranges::reverse(items);
            for (auto* item : items) {
                std::vector<InputSection*> order;
                std::ranges::copy_if(item->sections, std::back_inserter(order), [](auto* section) { return reorders(*section); });
                // One section alone has no order, and a neighbor may expect it there.
                if (order.size() < 2 || std::ranges::none_of(order, [&](auto* section) { return places.contains(section); }) ||
                    std::ranges::any_of(item->sections, [](auto* section) { return section->flags & elf::shf_link_order; })) continue;
                const auto before = item->offset;
                cache::Region region{output->address + before, 0};
                for (const auto* section : item->sections)
                    if (section->first) region.start = std::max(region.start, address(*section) + section->size);
                const auto* last = order.back();
                Address size = 0, low = cache::nowhere, high = 0, period = 1;
                std::vector<cache::KeptUnit> units;
                for (const auto* section : order) {
                    const auto place = places.find(section);
                    const auto& cache = caches[!code(*section)];
                    if (cache) period = std::max(period, cache->size / cache->ways);
                    size += section->size + section->alignment;
                    if (place != places.end()) {
                        low = std::min(low, place->second->address);
                        high = std::max(high, place->second->address + section->size);
                    }
                    const auto count = place == places.end() ? 0 : place->second->visits;
                    units.push_back({place == places.end() ? cache::nowhere : place->second->address, section->size,
                                     section->alignment, count > rare ? static_cast<double>(count) : 0});
                }
                if (end_at) {
                    region.end = address(*last) + last->size;
                    const auto behind = output->address + output->size - region.end;
                    if (high > region.end && high <= *end_at - behind) region.end = high;
                    region.start = region.end - std::min(region.end, 2 * size + period);
                } else {
                    region.end = region.start + std::min(UINT64_MAX - region.start, 2 * size + period);
                }
                const auto positions = cache::keep(region, end_at.has_value(), period, units,
                                                   opening(output, low, high, end_at.has_value()));
                if (positions.empty()) continue;
                std::unordered_map<const InputSection*, Address> position;
                for (std::size_t i = 0; i < order.size(); ++i) position.emplace(order[i], positions[i]);
                const auto moved = [&] {
                    return std::ranges::any_of(order, [&](auto* section) { return address(*section) != position.at(section); });
                };
                if (!moved()) continue;

                changed.emplace_back(item, item->sections);
                const auto rank = [&](const InputSection* section) {
                    const auto it = position.find(section);
                    return it == position.end() ? std::pair{section->first ? 0 : 2, Address{}} : std::pair{1, it->second};
                };
                std::ranges::stable_sort(item->sections, {}, rank);
                std::ranges::sort(order, {}, rank);
                auto base = output->address;
                auto end = position.at(order.back()) + order.back()->size;
                if (end_at) {
                    base = (position.at(order.front()) - before) & ~(output->alignment - 1);
                    end = region.end;
                }
                item->order_end = end - base;
                for (const auto* section : order) item->order_slots[section] = position.at(section) - base;
                std::string failure;
                if (diagnostics_.probe([&] {
                        return layout() && build_segments() && (!thorough || sound());
                    }, &failure) && !moved()) continue;
                notes.push_back("the cache map does not fit " + output->name + (failure.empty() ? "" : ": " + failure));
                if (!undo(changed.size() - 1)) return false;
            }
        }
        return true;
    };
    if (!apply(false)) return false;
    if (!changed.empty() && !diagnostics_.probe(sound)) {
        // Find the descriptions whose places the link rejects.
        notes.clear();
        if (!undo(0) || !apply(true)) return false;
    }
    for (const auto& note : notes) diagnostics_.command_note(note);
    return true;
}

// Orders sections by replaying the traces of the link that wrote the map.
bool Link::place_for_caches(const CacheMap& map, std::span<const std::optional<CacheGeometry>, 2> caches,
                            bool has_thunks) {
    std::vector<Address> addresses;
    std::unordered_map<const InputSection*, std::uint32_t> ids;
    std::vector<std::pair<const OutputSection*, std::uint32_t>> outputs;
    std::vector<std::pair<const Symbol*, std::uint32_t>> markers;
    std::vector<CapturePiece> ranges, sections;
    std::vector<const NamedPlace*> range_places;
    std::map<Address, std::uint32_t> symbols;
    for (const auto& output : map.outputs) {
        const auto start = captured(output.address);
        if (output.size > captured_memory - start) continue;
        const auto it = std::ranges::find(outputs_, output.name, &OutputSection::name);
        const auto id = static_cast<std::uint32_t>(addresses.size());
        ranges.push_back({start, start + output.size, id});
        range_places.push_back(&output);
        if (it != outputs_.end()) outputs.emplace_back(it->get(), id);
        addresses.push_back(it == outputs_.end() ? output.address : (*it)->address);
    }
    for (const auto& marker : map.symbols) {
        const auto* symbol = find(marker.name);
        if (!symbol || !symbol->script) continue;
        const auto id = static_cast<std::uint32_t>(addresses.size());
        symbols[captured(marker.address)] = id;
        markers.emplace_back(symbol, id);
        addresses.push_back(symbol->value);
    }
    bool changed = false;
    for (std::size_t i = 0; i < map.sections.size(); ++i) {
        const auto& place = map.sections[i];
        const auto start = captured(place.address);
        if (place.size > captured_memory - start) continue;
        const auto* section = map.found[i];
        if (!section || section->size != place.size || fingerprint(*section) != place.hash) {
            changed = true;
            sections.push_back({start, start + place.size, none});
            continue;
        }
        const auto id = static_cast<std::uint32_t>(addresses.size());
        ids.emplace(section, id);
        sections.push_back({start, start + place.size, id});
        addresses.push_back(address(*section));
    }
    std::vector<const InputSection*> unknown;
    each_section(files_, [&](const InputSection& section, std::uint32_t) {
        if (section.size && !ids.contains(&section)) unknown.push_back(&section);
    });
    if (changed || !unknown.empty())
        diagnostics_.command_note("missing, ambiguous or changed sections keep their layout positions");
    std::vector<const InputSection*> section_of(addresses.size());
    for (const auto& [section, id] : ids) section_of[id] = section;

    // Pairs of output sections whose inputs share addresses.
    std::unordered_map<std::string_view, std::size_t> range_of;
    for (std::size_t i = 0; i < ranges.size(); ++i) range_of.emplace(range_places[i]->name, i);
    std::set<std::pair<std::size_t, std::size_t>> clashes;
    std::ranges::sort(sections, {}, &CapturePiece::start);
    for (std::size_t i = 0; i < sections.size(); ++i) {
        if (sections[i].id == none) continue;
        const auto a = range_of.find(section_of[sections[i].id]->output->name);
        for (std::size_t j = i + 1; j < sections.size() && sections[j].start < sections[i].end; ++j) {
            if (sections[j].id == none) continue;
            const auto b = range_of.find(section_of[sections[j].id]->output->name);
            if (a == range_of.end() || b == range_of.end() || a == b) continue;
            clashes.insert({a->second, b->second});
            clashes.insert({b->second, a->second});
        }
    }

    // What a capture found at its addresses. The images it names were there,
    // and nothing whose inputs share their addresses. Where only others
    // share addresses, those stay as captured.
    std::vector<bool> mapped(addresses.size());
    const auto view = [&](const CaptureFile& capture) {
        std::vector<bool> named(ranges.size()), absent(ranges.size());
        for (std::size_t i = 0; i < ranges.size(); ++i) named[i] = capture.names(range_places[i]->name);
        for (const auto& [a, b] : clashes) if (named[a] && !named[b]) absent[b] = true;
        std::vector<CapturePiece> unclear;
        for (std::size_t a = 0; a < ranges.size(); ++a) {
            for (std::size_t b = 0; b < a; ++b) {
                if (named[a] || named[b] || absent[a] || absent[b]) continue;
                const auto start = std::max(ranges[a].start, ranges[b].start), end = std::min(ranges[a].end, ranges[b].end);
                if (start < end) unclear.push_back({start, end, none});
            }
        }
        const auto overlaps = [&](Address start, Address end) {
            return std::ranges::any_of(unclear, [&](const auto& range) { return range.start < end && start < range.end; });
        };
        auto anchors = symbols;
        std::vector<CapturePiece> present;
        std::unordered_set<std::string_view> gone;
        for (std::size_t i = 0; i < ranges.size(); ++i) {
            if (absent[i]) {
                gone.insert(range_places[i]->name);
                continue;
            }
            present.push_back(ranges[i]);
            if (auto [it, added] = anchors.try_emplace(ranges[i].start, ranges[i].id); !added && it->second == none)
                it->second = ranges[i].id;
            anchors.try_emplace(ranges[i].end, none);
        }
        std::ranges::sort(present, {}, &CapturePiece::start);
        std::vector<CapturePiece> pieces;
        for (const auto& section : sections) {
            if (overlaps(section.start, section.end) ||
                (section.id != none && gone.contains(section_of[section.id]->output->name))) continue;
            pieces.push_back(section);
            if (section.id != none) mapped[section.id] = true;
        }
        // Known sections last: they take precedence.
        std::ranges::sort(pieces, {}, [](const CapturePiece& piece) { return std::pair(piece.id != none, piece.start); });
        // A script reservation extends from its symbol to the next symbol or input.
        for (const auto& piece : pieces) {
            anchors.erase(anchors.upper_bound(piece.start), anchors.lower_bound(piece.end));
            anchors[piece.start] = piece.id;
            anchors.try_emplace(piece.end, none);
        }
        pieces.clear();
        auto range = present.begin();
        CapturePiece enclosing{};
        for (auto it = anchors.begin(); it != anchors.end() && std::next(it) != anchors.end(); ++it) {
            while (range != present.end() && range->start <= it->first) {
                if (range->end > enclosing.end) enclosing = *range;
                ++range;
            }
            const auto end = std::next(it)->first;
            if (overlaps(it->first, end)) continue;
            if (it->second != none) pieces.push_back({it->first, end, it->second});
            else if (end <= enclosing.end) {
                // Unnamed reservations follow the containing output.
                pieces.push_back({it->first, end, enclosing.id, it->first - enclosing.start});
            }
        }
        return pieces;
    };

    std::unordered_set<const InputSection*> pinned(source_roots_.begin(), source_roots_.end());
    std::vector<std::pair<const Symbol*, Address>> exported_values;
    for (const auto& symbol : symbols_) {
        if (!symbol.defined() || !(symbol.forced_undefined || exports_to_scope_)) continue;
        if (symbol.section) pinned.insert(symbol.section);
        else if (exports_to_scope_ && symbol.script) exported_values.emplace_back(&symbol, symbol.value);
    }
    const auto entry = options_.entry.value_or(script_.entry.value_or(default_entry_symbol));
    if (const auto* symbol = find(entry); symbol && symbol->section) pinned.insert(symbol->section);
    pinned.insert(unknown.begin(), unknown.end());
    std::vector<std::pair<const InputSection*, Address>> fixed_addresses;
    for (auto* section : pinned)
        if (section->output) fixed_addresses.emplace_back(section, address(*section));
    const auto refresh = [&] {
        for (const auto& [section, id] : ids) addresses[id] = address(*section);
        for (const auto& [output, id] : outputs) addresses[id] = output->address;
        for (const auto& [symbol, id] : markers) addresses[id] = symbol->value;
    };
    struct Run {
        Placement* placement;
        Placement::Item* item;
        std::size_t begin;
        std::size_t end;
        // The start of the output, which slots count from.
        Address origin;
        Address growth;
    };
    // The captures that name the same images.
    struct Scene {
        std::vector<CapturePiece> pieces;
        std::array<std::unique_ptr<Replay>, 2> replays;
        std::vector<std::size_t> captures;
    };
    std::map<std::vector<std::string>, Scene> scenes;
    for (std::size_t i = 0; i < options_.cache_traces.size(); ++i) {
        const auto& trace = options_.cache_traces[i];
        for (const auto& image : trace.images) {
            const CaptureFile one{{}, {image}};
            if (std::ranges::any_of(range_places, [&](const auto* output) { return one.names(output->name); })) continue;
            diagnostics_.command_error("no output of an image '" + image + "' in the cache map");
            return false;
        }
        const auto [it, added] = scenes.try_emplace(trace.images);
        auto& scene = it->second;
        if (added) {
            scene.pieces = view(trace);
            for (bool data : {true, false})
                if (caches[data]) scene.replays[data] = std::make_unique<Replay>(*caches[data], scene.pieces, data);
        }
        scene.captures.push_back(i);
        if (!Replay::read(trace, diagnostics_, scene.replays[0].get(), scene.replays[1].get())) return false;
    }
    std::erase_if(ids, [&](const auto& pair) { return !mapped[pair.second]; });
    std::vector<std::uint64_t> visits(addresses.size());
    for (const auto& [images, scene] : scenes)
        for (const auto& replay : scene.replays) if (replay) replay->count_visits(visits);
    for (const auto& [section, id] : ids) cache_visits_[section] = visits[id];
    const auto score = [&](bool data, std::span<const Address> places) {
        std::vector<std::uint64_t> result(options_.cache_traces.size());
        for (const auto& [images, scene] : scenes) {
            const auto misses = scene.replays[data]->score(places);
            for (std::size_t i = 0; i < misses.size(); ++i) result[scene.captures[i]] = misses[i];
        }
        return result;
    };
    std::array<std::vector<std::uint64_t>, 2> before, after;
    // A description can collect both code and data. Undo only the runs
    // belonging to the rejected cache.
    struct SavedRun {
        std::size_t begin;
        std::vector<InputSection*> sections;
        std::optional<std::uint64_t> order_end;
        Placement* placement;
        std::optional<Placement::OrderAnchor> order_phase;
    };
    std::array<std::map<Placement::Item*, std::vector<SavedRun>>, 2> saved;
    const auto restore = [&](bool data) {
        for (auto& [item, runs] : saved[data]) {
            for (const auto& run : runs) {
                std::ranges::copy(run.sections, std::span(item->sections).subspan(run.begin).begin());
                for (auto* section : run.sections) item->order_slots.erase(section);
            }
            if (!saved[!data].contains(item)) {
                item->order_slots.clear();
                item->order_end.reset();
            }
            auto* placement = runs.front().placement;
            if (std::ranges::none_of(placement->items, [](const auto& other) { return other.order_end.has_value(); }))
                placement->order_phase.reset();
        }
        saved[data].clear();
        return layout() && build_segments();
    };
    for (bool data : {true, false})
        if (caches[data]) before[data] = score(data, addresses);
    const auto valid = [&](std::string& failure) {
        failure.clear();
        std::string reported;
        const bool result = diagnostics_.probe([&] {
            if (!layout() || !build_segments() || !check_cross_references()) return false;
            for (const auto& [section, old] : fixed_addresses)
                if (address(*section) != old) {
                    failure = "'" + section->name + "' would move";
                    return false;
                }
            for (const auto& [symbol, old] : exported_values)
                if (symbol->value != old) {
                    failure = "'" + symbol->name + "' would change";
                    return false;
                }
            return write_contents() && (!options_.fatal_warnings || !diagnostics_.warnings());
        }, &reported);
        if (failure.empty()) failure = std::move(reported);
        return result;
    };
    // Runs that a layout check rejected, and why.
    struct Held {
        const Placement::Item* item;
        std::size_t begin;
        std::string note;
    };
    std::vector<Held> held;
    // Places the inputs of one cache. Runs that a layout check rejects keep
    // their order, and the result is false.
    const auto place = [&](bool data, bool room) {
        const auto& model = *caches[data];
        std::vector<Run> runs;
        std::vector<cache::Unit> units;
        std::vector<cache::Region> regions;
        std::vector<std::uint32_t> unit_ids(addresses.size(), none);
        for (const auto& placement : placements_) {
            if (!reorders(*placement)) continue;
            const auto* output = placement->output;
            const bool down = placement->end_at.has_value();
            auto base = output->address + placement->order_phase_offset(output->address);
            Address shift = 0;
            for (auto& item : placement->items) {
                if (!reorders(item) || (item.order_end && !saved[!data].contains(&item))) continue;
                const auto movable = [&](const InputSection* section) {
                    return reorders(*section) && ids.contains(section) && code(*section) != data && !pinned.contains(section);
                };
                std::size_t begin = 0;
                for (std::size_t i = 0; i <= item.sections.size(); ++i) {
                    if (i < item.sections.size() && movable(item.sections[i])) continue;
                    if (i - begin > 1) {
                        const auto* last = item.sections[i - 1];
                        auto start = captured(address(*item.sections[begin])) + shift;
                        auto end = captured(address(*last)) + last->size + shift;
                        Address growth = 0;
                        // Room for the gaps between sections. An end_at output
                        // grows downwards, which moves all of it.
                        const bool grows = down ? runs.empty() || runs.back().placement != placement.get() : !shift;
                        if (i == item.sections.size() && !begin && grows) {
                            const auto part = (end - start) / 128;
                            growth = !room ? 0 : options_.cache_trace_slack.value_or(
                                std::clamp<Address>(part - part % model.line, model.line, 4096));
                            if (down) {
                                if (growth > captured(base)) growth = 0;
                                base -= growth;
                                start -= growth;
                            } else {
                                if (growth > captured_memory - end) growth = 0;
                                shift = growth;
                                end += growth;
                            }
                        }
                        for (auto j = begin; j < i; ++j) {
                            const auto* section = item.sections[j];
                            unit_ids[ids.at(section)] = static_cast<std::uint32_t>(units.size());
                            units.push_back({captured(address(*section)), section->size, section->alignment,
                                             static_cast<std::uint32_t>(regions.size())});
                        }
                        runs.push_back({placement.get(), &item, begin, i, base, growth});
                        regions.push_back({start, end});
                    }
                    begin = i + 1;
                }
            }
        }
        if (units.empty()) return true;
        const cache::Geometry geometry{model.line, static_cast<std::uint32_t>(model.size / model.line / model.ways),
                                       static_cast<std::uint32_t>(model.ways)};
        std::vector<cache::Window> windows;
        for (const auto& [images, scene] : scenes)
            std::ranges::move(scene.replays[data]->sample(addresses, unit_ids), std::back_inserter(windows));
        auto trial = addresses;
        const auto positions = cache::place(geometry, regions, units, windows, [&](std::span<const Address> places) {
            for (std::size_t id = 0; id < trial.size(); ++id)
                if (unit_ids[id] != none) trial[id] = places[unit_ids[id]];
            return total(score(data, trial));
        });
        const auto position = [&](const InputSection* section) { return positions[unit_ids[ids.at(section)]]; };
        const auto inputs = [&](std::size_t r) {
            return std::span(runs[r].item->sections).subspan(runs[r].begin, runs[r].end - runs[r].begin);
        };
        const auto describe = [&](std::size_t r) {
            return std::to_string(inputs(r).size()) + " inputs in " + inputs(r).front()->output->name;
        };
        const auto move = [&](std::size_t r) {
            const auto& run = runs[r];
            auto& item = *run.item;
            const auto order = inputs(r);
            const bool down = run.placement->end_at.has_value();
            saved[data][&item].push_back({run.begin, {order.begin(), order.end()}, item.order_end,
                                          run.placement, run.placement->order_phase});
            if (!item.order_end) {
                const auto* last = item.sections.back();
                item.order_end = last->offset + last->size;
                // An unslotted empty input otherwise marks the end of a reserved range.
                for (auto* section : item.sections)
                    if (!section->size) item.order_slots.emplace(section, section->offset);
            }
            std::ranges::sort(order, {}, position);
            auto origin = captured(run.origin);
            auto end = regions[r].end;
            if (!down) {
                // The slots keep their alignment and lines when what stands
                // before the output changes its size.
                Address alignment = run.placement->output->alignment;
                for (const auto& cache : caches) if (cache) alignment = std::max<Address>(alignment, cache->line);
                run.placement->order_phase = Placement::OrderAnchor{run.origin % alignment, alignment};
                // Give back the space that no section used.
                end = position(order.back()) + order.back()->size;
            } else if (run.growth && std::ranges::count(runs, run.placement, &Run::placement) == 1) {
                origin = (position(order.front()) - item.offset) & ~(run.placement->output->alignment - 1);
            }
            for (auto* section : order) item.order_slots[section] = position(section) - origin;
            if (run.end == item.sections.size()) item.order_end = end - origin;
        };
        const auto undo = [&](std::size_t r) {
            auto& item = *runs[r].item;
            auto& own = saved[data][&item];
            const auto run = std::move(own.back());
            own.pop_back();
            std::ranges::copy(run.sections, std::span(item.sections).subspan(run.begin).begin());
            for (auto* section : run.sections) item.order_slots.erase(section);
            item.order_end = run.order_end;
            run.placement->order_phase = run.order_phase;
            if (!run.order_end) item.order_slots.clear();
            if (own.empty()) saved[data].erase(&item);
        };
        const auto release = [&](std::size_t r) {
            std::erase_if(held, [&](const Held& run) { return run.item == runs[r].item && run.begin == runs[r].begin; });
        };
        const auto placed = [&](std::size_t r) {
            release(r);
            if (options_.verbose) diagnostics_.command_note("placing " + describe(r) + " with " +
                                                            std::to_string(runs[r].growth) + " bytes slack");
        };
        std::vector<std::size_t> moving;
        std::vector<std::uint64_t> weights(runs.size());
        for (std::size_t r = 0; r < runs.size(); ++r) {
            if (std::ranges::all_of(inputs(r), [&](auto* s) { return captured(address(*s)) == position(s); })) continue;
            for (const auto* section : inputs(r)) weights[r] += visits[ids.at(section)];
            moving.push_back(r);
        }
        if (moving.empty()) return true;
        std::string failure;
        for (const auto r : moving) move(r);
        if (valid(failure)) {
            std::ranges::for_each(moving, placed);
            return true;
        }
        if (options_.verbose) diagnostics_.command_note(std::string("cache placement ") + (room ? "with" : "without") +
                                                        " slack failed layout checks: " + failure);
        // Keep the runs that pass on their own, the most visited first.
        for (const auto r : moving | std::views::reverse) undo(r);
        if (!layout() || !build_segments()) return false;
        std::ranges::stable_sort(moving, std::greater{}, [&](std::size_t r) { return weights[r]; });
        bool all = true;
        for (const auto r : moving) {
            move(r);
            if (valid(failure)) {
                placed(r);
                continue;
            }
            undo(r);
            if (!layout() || !build_segments()) return false;
            all = false;
            release(r);
            held.push_back({runs[r].item, runs[r].begin,
                            "cache placement keeps the order of " + describe(r) + ": " + failure});
        }
        return all;
    };
    for (bool data : {true, false}) {
        if (!caches[data] || !total(before[data]) || has_thunks) continue;
        // A script can leave no room to grow.
        for (bool room : {true, false}) {
            const bool all = place(data, room);
            if (!all && (!layout() || !build_segments())) return false;
            refresh();
            if (all || options_.cache_trace_slack == 0) break;
        }
        for (const auto& run : held) diagnostics_.command_note(run.note);
        held.clear();
    }
    // Moving code can move data too. Score the final addresses again
    // whenever a rejected order changes the layout.
    while (true) {
        bool again = false;
        for (bool data : {true, false}) {
            if (!caches[data]) continue;
            after[data] = saved[0].empty() && saved[1].empty() ? before[data] : score(data, addresses);
            if (saved[data].empty() || total(after[data]) < total(before[data])) continue;
            if (!restore(data)) return false;
            refresh();
            again = true;
            break;
        }
        if (!again) break;
    }
    if (!options_.verbose) return true;
    for (bool data : {true, false}) {
        if (!caches[data]) continue;
        const auto report = [&](std::string name, Address old, Address now) {
            diagnostics_.command_note(name + " (" + std::to_string(old) + " -> " + std::to_string(now) + " misses)");
        };
        report(data ? "data cache" : "instruction cache", total(before[data]), total(after[data]));
        for (std::size_t i = 0; i < after[data].size(); ++i)
            report(options_.cache_traces[i].path.string(), before[data][i], after[data][i]);
    }
    return true;
}

} // namespace cross::linker
