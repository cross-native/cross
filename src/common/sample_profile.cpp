// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/sample_profile.hpp"

#include "common/compression.hpp"
#include "common/uint128.hpp"

#include <algorithm>
#include <charconv>
#include <deque>
#include <limits>
#include <sstream>

namespace cross::sample {

namespace {

constexpr std::string_view hex = "0123456789ABCDEF";

bool literal(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
}

bool component(std::string_view token) {
    if (token.empty()) return false;
    while (!token.empty()) {
        if (literal(static_cast<unsigned char>(token.front()))) {
            token.remove_prefix(1);
            continue;
        }
        if (token.front() != '%' || token.size() < 3) return false;
        const auto hi = hex.find(token[1]);
        const auto lo = hex.find(token[2]);
        if (hi == hex.npos || lo == hex.npos || literal(static_cast<unsigned char>(hi * 16 + lo)))
            return false;
        token.remove_prefix(3);
    }
    return true;
}

bool line_identity(std::string_view id) {
    if (!id.starts_with('@')) return component(id);
    id.remove_prefix(1);
    const auto slash = id.find('/');
    return slash != id.npos && component(id.substr(0, slash)) && component(id.substr(slash + 1));
}

} // namespace

// The wire identity uses tokens that survive both sample text and map dumps.
std::string escape_token(std::string_view text) {
    std::string result;
    for (const char character : text) {
        const auto c = static_cast<unsigned char>(character);
        if (literal(c)) {
            result += static_cast<char>(c);
        } else {
            result += '%';
            result += hex[c >> 4];
            result += hex[c & 15];
        }
    }
    return result;
}

std::string_view local_symbol(std::string_view symbol) {
    constexpr std::string_view prefix = "__cross_static_";
    if (!symbol.starts_with(prefix)) return symbol;
    const auto rest = symbol.substr(prefix.size());
    const auto separator = rest.find('_');
    if (separator == std::string_view::npos || separator == 0 ||
        !std::ranges::all_of(rest.substr(0, separator),
                             [](char c) { return c >= '0' && c <= '9'; }))
        return symbol;
    return rest.substr(separator + 1);
}

std::vector<std::uint64_t> conserve_block_counts(
    std::uint32_t entry, std::span<const std::vector<std::uint32_t>> successors,
    std::span<const BlockCount> samples) {
    struct Arc {
        std::size_t to;
        std::size_t reverse;
        std::uint64_t capacity;
        int cost;
    };
    const auto source = 2 * samples.size();
    const auto sink = source + 1;
    constexpr auto unlimited = std::numeric_limits<std::uint64_t>::max();
    std::vector<std::vector<Arc>> graph(sink + 1);
    const auto add = [&](std::size_t from, std::size_t to, std::uint64_t capacity, int cost) {
        const auto index = graph[from].size();
        graph[from].push_back({to, graph[to].size(), capacity, cost});
        graph[to].push_back({from, index, 0, -cost});
        return index;
    };
    const auto incoming = [](std::size_t id) { return 2 * id; };
    const auto outgoing = [&](std::size_t id) { return incoming(id) + 1; };

    // Start with the samples on the arc through each block. Balance the
    // resulting excess at its output and deficit at its input. A path may
    // carry that flow through CFG arcs, increase another block's count, or
    // pay to cancel a count. Returns feed the entry to close the flow.
    std::vector<std::uint32_t> reachable{entry};
    std::vector<bool> seen(samples.size());
    seen[entry] = true;
    std::vector<std::size_t> increase(samples.size()), decrease(samples.size());
    for (std::size_t at = 0; at < reachable.size(); ++at) {
        const auto block = reachable[at];
        const auto in = incoming(block);
        const auto out = outgoing(block);
        const auto count = samples[block].executions;
        const auto observed = samples[block].observed;
        increase[block] = add(in, out, unlimited - count, observed ? 2 : 0);
        decrease[block] = add(out, in, count, observed ? 4 : 1);
        if (count != 0) {
            add(source, out, count, 0);
            add(in, sink, count, 0);
        }
        if (successors[block].empty()) add(out, incoming(entry), unlimited, 0);
        for (const auto next : successors[block]) {
            add(out, incoming(next), unlimited, 0);
            if (!seen[next]) {
                seen[next] = true;
                reachable.push_back(next);
            }
        }
    }

    // Send as much flow as possible along each cheapest residual path.
    // Reverse arcs let a later path undo a choice made by an earlier one.
    constexpr auto infinity = std::numeric_limits<std::int64_t>::max();
    std::vector<std::int64_t> distance(graph.size());
    std::vector<std::pair<std::size_t, std::size_t>> parent(graph.size());
    std::vector<bool> queued(graph.size());
    for (;;) {
        std::ranges::fill(distance, infinity);
        distance[source] = 0;
        std::deque<std::size_t> queue{source};
        queued[source] = true;
        while (!queue.empty()) {
            const auto from = queue.front();
            queue.pop_front();
            queued[from] = false;
            if (from == sink) continue;
            for (std::size_t index = 0; index < graph[from].size(); ++index) {
                const auto& arc = graph[from][index];
                const auto cost = distance[from] + arc.cost;
                if (arc.capacity == 0 || cost >= distance[arc.to]) continue;
                distance[arc.to] = cost;
                parent[arc.to] = {from, index};
                if (!queued[arc.to]) {
                    queue.push_back(arc.to);
                    queued[arc.to] = true;
                }
            }
        }
        if (distance[sink] == infinity) break;
        auto amount = unlimited;
        for (auto at = sink; at != source;) {
            const auto [from, index] = parent[at];
            amount = std::min(amount, graph[from][index].capacity);
            at = from;
        }
        for (auto at = sink; at != source;) {
            const auto [from, index] = parent[at];
            auto& arc = graph[from][index];
            arc.capacity -= amount;
            graph[at][arc.reverse].capacity += amount;
            at = from;
        }
    }
    std::vector<std::uint64_t> counts(samples.size());
    for (const auto block : reachable) {
        const auto& added = graph[incoming(block)][increase[block]];
        const auto& cancelled = graph[outgoing(block)][decrease[block]];
        counts[block] = cancelled.capacity + graph[added.to][added.reverse].capacity;
    }
    return counts;
}

std::optional<std::uint64_t> Record::count(Key key) const {
    const auto found = lines.find(key);
    if (found == lines.end()) return std::nullopt;
    return found->second;
}

std::optional<std::uint64_t> Record::inlined_entries(std::uint32_t offset) const {
    const auto line = lines.lower_bound(Key{offset, 0});
    if (line != lines.end() && line->first.offset == offset) return std::nullopt;
    std::optional<std::uint64_t> count;
    for (const auto& record : inlined) {
        if (record.site.offset == offset) count = std::max(count.value_or(0), record.entries());
    }
    return count;
}

const Record* Record::inlined_at(Key at, std::string_view callee, std::string_view callee_id) const {
    for (const auto& record : inlined) {
        if (record.site == at && record.matches(callee, callee_id)) return &record;
    }
    return nullptr;
}

bool BodyLines::stale(const Record& record) const {
    // Discriminators can change with the CFG. Count a written line once,
    // and exclude offset zero, which can be the prologue alone.
    std::set<std::uint32_t> offsets;
    for (const auto& [key, count] : record.lines)
        if (count && key.offset) offsets.insert(key.offset);
    for (const auto& [key, targets] : record.calls) {
        for (const auto& [name, count] : targets) {
            if (!count) continue;
            if (calls.contains({key.offset, name})) return false;
            if (key.offset) offsets.insert(key.offset);
        }
    }
    for (const auto& child : record.inlined) {
        if (!child.entries()) continue;
        if (child.identity.empty() ? calls.contains({child.site.offset, child.name})
                                   : call_ids.contains({child.site.offset, child.identity})) return false;
        if (child.site.offset) offsets.insert(child.site.offset);
    }

    std::size_t matched = 0, past = 0;
    for (const auto offset : offsets) {
        if (code.contains(offset)) ++matched;
        else if (offset > end) ++past;
    }
    // Neither sparse sampling nor an isolated stray row implies a rewrite.
    return past >= 2 && 2 * matched <= offsets.size() && 2 * matched <= code.size();
}

std::uint64_t Record::entries() const {
    if (head) return head;
    const Record* first = nullptr;
    for (const auto& record : inlined) {
        if (!first || record.site < first->site) first = &record;
    }
    std::uint64_t count = 0;
    if (!lines.empty() && (!first || lines.begin()->first <= first->site)) {
        count = lines.begin()->second;
    } else if (first) {
        count = first->entries();
    }
    return count ? count : total != 0;
}

std::uint64_t Record::calls_on(std::uint32_t offset, std::string_view callee,
                               std::string_view callee_id) const {
    std::optional<std::uint64_t> targeted;
    for (auto line = calls.lower_bound(Key{offset, 0});
         line != calls.end() && line->first.offset == offset; ++line) {
        if (const auto found = line->second.find(callee); found != line->second.end())
            targeted = targeted.value_or(0) + found->second;
    }
    if (targeted) return *targeted;
    std::uint64_t count = 0;
    for (auto line = lines.lower_bound(Key{offset, 0});
         line != lines.end() && line->first.offset == offset; ++line)
        count = std::max(count, line->second);
    for (const auto& record : inlined) {
        if (record.site.offset == offset && record.matches(callee, callee_id))
            count = std::max(count, record.entries());
    }
    return count;
}

const Record* Record::inline_probe(std::uint32_t call, const ProbeFunction& callee) const {
    if (!callee.defined) return nullptr;
    for (const auto& record : inlined)
        if (record.site.offset == call && record.identity == callee.identity &&
            record.checksum == callee.checksum) return &record;
    return nullptr;
}

std::optional<std::uint64_t> Record::probe_call(std::uint32_t call, const ProbeFunction& callee) const {
    if (!call) return std::nullopt;
    auto count = this->count({call, 0});
    if (const auto found = calls.find({call, 0}); found != calls.end()) {
        const auto target = found->second.find(callee.identity);
        count = target == found->second.end() ? std::nullopt : std::optional(target->second);
    }
    if (const auto* child = inline_probe(call, callee)) {
        if (const auto entries = child->count({1, 0}))
            count = count.value_or(0) + std::min(*entries, UINT64_MAX - count.value_or(0));
    }
    return count;
}

const Record* Profile::find(std::string_view name, std::string_view id) const {
    if (!identified.empty()) {
        const auto found = identified.find(id);
        if (found != identified.end()) return &found->second;
    }
    const auto found = functions.find(name);
    return found == functions.end() ? nullptr : &found->second;
}

const Record* Profile::find_probe(const ProbeFunction& function) const {
    if (!function.defined) return nullptr;
    const auto variants = probes.find(function.identity);
    if (variants == probes.end()) return nullptr;
    const auto found = variants->second.find(function.checksum);
    return found == variants->second.end() ? nullptr : &found->second;
}

const Record* Profile::stale_probe(const ProbeFunction& function) const {
    if (!function.defined) return nullptr;
    const auto variants = probes.find(function.identity);
    if (variants == probes.end() || variants->second.contains(function.checksum)) return nullptr;
    const Record* result = nullptr;
    for (const auto& [checksum, record] : variants->second)
        if (!record.fingerprints.empty() && (!result || record.total > result->total)) result = &record;
    return result;
}

std::uint32_t call_fingerprint(std::string_view identity) {
    std::uint32_t hash = 2166136261U;
    for (const char c : identity) hash = (hash ^ static_cast<unsigned char>(c)) * 16777619U;
    return hash ? hash : 1;
}

namespace {

using Probe = ProbeShape::Probe;
using ProbeIds = std::map<std::uint32_t, std::uint32_t>;

// The ID in NOW of each ID in WAS that has the same probe. Both are in ID order.
ProbeIds common_probes(const std::vector<std::pair<std::uint32_t, Probe>>& was, const std::vector<Probe>& now) {
    ProbeIds ids;
    std::size_t first = 0, last_was = was.size(), last_now = now.size();
    const auto keep = [&](std::size_t a, std::size_t b) {
        ids.emplace(was[a].first, static_cast<std::uint32_t>(b + 1));
    };
    for (; first < last_was && first < last_now && was[first].second == now[first]; ++first) keep(first, first);
    for (; last_was > first && last_now > first && was[last_was - 1].second == now[last_now - 1]; --last_was, --last_now)
        keep(last_was - 1, last_now - 1);
    const auto rows = last_was - first, columns = last_now - first;
    if (constexpr std::size_t limit = 1U << 24; rows && columns && columns <= limit / rows) {
        // The length of the longest common subsequence from each pair on.
        std::vector<std::uint32_t> length((rows + 1) * (columns + 1));
        const auto at = [&](std::size_t a, std::size_t b) -> std::uint32_t& { return length[a * (columns + 1) + b]; };
        for (auto a = rows; a-- > 0;) for (auto b = columns; b-- > 0;)
            at(a, b) = was[first + a].second == now[first + b] ? at(a + 1, b + 1) + 1 : std::max(at(a + 1, b), at(a, b + 1));
        for (std::size_t a = 0, b = 0; a < rows && b < columns;) {
            if (was[first + a].second == now[first + b]) keep(first + a++, first + b++);
            else if (at(a + 1, b) >= at(a, b + 1)) ++a;
            else ++b;
        }
    }
    // A block that moved past another one is still recognized if it is unique.
    std::set<std::uint32_t> taken;
    for (const auto& [from, to] : ids) taken.insert(to);
    std::map<Probe, std::pair<std::vector<std::uint32_t>, std::vector<std::uint32_t>>> left;
    for (const auto& [id, probe] : was) if (!ids.contains(id)) left[probe].first.push_back(id);
    for (std::size_t b = 0; b < now.size(); ++b)
        if (const auto id = static_cast<std::uint32_t>(b + 1); !taken.contains(id)) left[now[b]].second.push_back(id);
    for (const auto& [probe, sides] : left)
        if (sides.first.size() == 1 && sides.second.size() == 1) ids.emplace(sides.first.front(), sides.second.front());
    // Changed blocks between two neighbours that match, as many as there were.
    taken.clear();
    for (const auto& [from, to] : ids) taken.insert(to);
    ProbeIds changed;
    std::pair<std::uint32_t, std::uint32_t> before{};
    for (const auto& next : ids) {
        const auto shift = std::int64_t{next.second} - next.first;
        if (shift == std::int64_t{before.second} - before.first) {
            for (auto at = std::ranges::upper_bound(was, before.first, {}, &std::pair<std::uint32_t, Probe>::first);
                 at != was.end() && at->first < next.first; ++at) {
                const auto to = static_cast<std::uint32_t>(at->first + shift);
                if (!taken.contains(to) && at->second.call == now[to - 1].call) changed.emplace(at->first, to);
            }
        }
        before = next;
    }
    ids.merge(changed);
    return ids;
}

} // namespace

std::optional<Record> match_probes(const Record& record, const ProbeShape& shape, const ProbeShapes& shapes) {
    ProbeIds ids;
    const bool stale = record.checksum != shape.function.checksum;
    if (stale) {
        std::map<std::uint32_t, Probe> probes;
        for (const auto& [id, fingerprint] : record.fingerprints) probes[id] = {fingerprint, false};
        // Several targets are those of an indirect call.
        for (const auto& [key, targets] : record.calls)
            if (targets.size() == 1) probes[key.offset] = {call_fingerprint(targets.begin()->first), true};
        for (const auto& child : record.inlined) probes[child.site.offset] = {call_fingerprint(child.identity), true};
        ids = common_probes({probes.begin(), probes.end()}, shape.probes);
    }
    const auto now = [&](Key key) -> std::optional<Key> {
        if (!stale) return key;
        const auto id = ids.find(key.offset);
        return id == ids.end() ? std::nullopt : std::optional(Key{id->second, 0});
    };
    auto result = record;
    result.checksum = shape.function.checksum;
    result.lines.clear();
    result.calls.clear();
    result.inlined.clear();
    UInt128 counted{}, kept{};
    for (const auto& [key, count] : record.lines) {
        counted = cross::add(counted, UInt128{count});
        if (const auto at = now(key)) {
            kept = cross::add(kept, UInt128{count});
            result.lines.emplace(*at, count);
        }
    }
    if (cross::add(kept, kept) < counted) return std::nullopt;
    for (const auto& [key, targets] : record.calls)
        if (const auto at = now(key)) result.calls.emplace(*at, targets);
    for (const auto& child : record.inlined) {
        const auto at = now(child.site);
        const auto callee = shapes.find(child.identity);
        auto inlined = callee == shapes.end() ? std::optional(child) : match_probes(child, *callee->second, shapes);
        if (!at || !inlined) continue;
        inlined->site = *at;
        result.inlined.push_back(std::move(*inlined));
    }
    return result;
}

namespace {

void collect_counts(const Record& record, std::vector<std::uint64_t>& counts) {
    for (const auto& [key, count] : record.lines) counts.push_back(count);
    for (const auto& inlined : record.inlined) collect_counts(inlined, counts);
}

} // namespace

std::uint64_t Profile::working_set_count(unsigned permille) const {
    std::vector<std::uint64_t> counts;
    for (const auto& [name, record] : functions) collect_counts(record, counts);
    for (const auto& [id, record] : identified) collect_counts(record, counts);
    return sample::working_set_count(std::move(counts), permille);
}

std::uint64_t working_set_count(std::vector<std::uint64_t> counts, unsigned permille) {
    std::sort(counts.begin(), counts.end(), std::greater<>());
    UInt128 total;
    for (const auto count : counts) total = add(total, UInt128{count});
    const auto [share, rest] = divide(multiply(total, UInt128{std::min(permille, 1000U)}),
                                      UInt128{1000});
    const auto wanted = rest == UInt128{} ? share : add(share, UInt128{1});
    UInt128 held;
    for (const auto count : counts) {
        held = add(held, UInt128{count});
        if (!(held < wanted)) return count;
    }
    return 0;
}

namespace {

template <class Number>
std::optional<Number> number(std::string_view text) {
    Number value{};
    if (text.empty() || !std::all_of(text.begin(), text.end(),
                                     [](char c) { return c >= '0' && c <= '9'; })) {
        return std::nullopt;
    }
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return value;
}

// A NAME:COUNT pair, whose name may itself contain colons.
std::optional<std::pair<std::string_view, std::uint64_t>> named_count(std::string_view text) {
    const auto colon = text.rfind(':');
    if (colon == std::string_view::npos || colon == 0) return std::nullopt;
    const auto value = number<std::uint64_t>(text.substr(colon + 1));
    if (!value) return std::nullopt;
    return std::pair{text.substr(0, colon), *value};
}

bool add(std::uint64_t& total, std::uint64_t value) {
    if (total > UINT64_MAX - value) return false;
    total += value;
    return true;
}

struct Occurrence {
    Record record;
    std::vector<Occurrence> children;
    std::optional<std::uint32_t> version;
    std::optional<std::uint64_t> checksum;
    unsigned line{};
    unsigned identity_line{};
    bool checksum_seen{};
    bool bad_checksum{};
    bool zero_fingerprint{};
};

bool merge(Record& to, Record from) {
    if (!add(to.total, from.total) || !add(to.head, from.head)) return false;
    for (const auto& [key, count] : from.lines)
        if (!add(to.lines[key], count)) return false;
    for (const auto& [key, targets] : from.calls)
        for (const auto& [name, count] : targets)
            if (!add(to.calls[key][name], count)) return false;
    to.fingerprints.merge(from.fingerprints);
    for (auto& child : from.inlined) {
        const auto found = std::ranges::find_if(to.inlined, [&](const Record& old) {
            if (child.site != old.site) return false;
            if (child.identity != old.identity) return false;
            return child.identity.empty() ? child.name == old.name : child.checksum == old.checksum;
        });
        if (found == to.inlined.end()) to.inlined.push_back(std::move(child));
        else if (!merge(*found, std::move(child))) return false;
    }
    return true;
}

bool probe_token(std::string_view token) {
    return !token.empty() && token.find_first_of(" \t\r\n:;,") == std::string_view::npos;
}

// A block-range estimate is usable by the linker when it was derived from
// these same probe observations while compiling the object that holds it.
std::uint64_t probe_signature(const Profile& profile) {
    std::uint64_t hash = 14695981039346656037ULL;
    const auto byte = [&](unsigned char value) { hash = (hash ^ value) * 1099511628211ULL; };
    const auto number = [&](std::uint64_t value) {
        for (unsigned index = 0; index < 8; ++index) {
            byte(static_cast<unsigned char>(value));
            value >>= 8;
        }
    };
    const auto text = [&](std::string_view value) {
        number(value.size());
        for (char c : value) byte(static_cast<unsigned char>(c));
    };
    const auto record_hash = [&](auto&& self, const Record& record) -> void {
        text(record.identity);
        number(record.checksum);
        number(record.site.offset);
        number(record.head);
        number(record.total);
        number(record.lines.size());
        for (const auto& [key, count] : record.lines) {
            number(key.offset);
            number(count);
        }
        for (const auto& [id, fingerprint] : record.fingerprints) number(fingerprint);
        number(record.calls.size());
        for (const auto& [key, targets] : record.calls) {
            number(key.offset);
            number(targets.size());
            for (const auto& [name, count] : targets) {
                text(name);
                number(count);
            }
        }
        std::vector<const Record*> children;
        for (const auto& child : record.inlined) children.push_back(&child);
        std::ranges::sort(children, [](const auto* left, const auto* right) {
            return std::tie(left->site, left->identity, left->checksum) <
                   std::tie(right->site, right->identity, right->checksum);
        });
        number(children.size());
        for (const auto* child : children) self(self, *child);
    };
    number(probe_version);
    if (!profile.probe_working_set.empty()) {
        number(profile.probe_working_set.size());
        for (const auto& [permille, count] : profile.probe_working_set) {
            number(permille);
            number(count);
        }
    }
    for (const auto& [identity, variants] : profile.probes)
        for (const auto& [checksum, record] : variants) record_hash(record_hash, record);
    return hash;
}

} // namespace

std::optional<Profile> parse(std::string_view text, std::string_view path,
                             Diagnostics& diagnostics, LineMatching matching) {
    Profile profile;
    bool valid = true;
    // The records that a line may belong to, by depth: a body line indented
    // by d spaces belongs to the record at depth d - 1.
    std::vector<Occurrence> roots;
    std::vector<Occurrence*> open;
    unsigned number_of_line = 0;
    const auto fail = [&](std::string_view message) {
        diagnostics.file_error(std::string(path) + ":" + std::to_string(number_of_line), message);
        valid = false;
    };
    std::size_t start = 0;
    while (start < text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        auto line = text.substr(start, end - start);
        start = end + 1;
        ++number_of_line;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty()) continue;
        std::size_t depth = 0;
        while (depth < line.size() && line[depth] == ' ') ++depth;
        const auto rest = line.substr(depth);
        if (rest.empty()) {
            fail("a line holds only spaces");
            continue;
        }
        if (depth == 0) {
            constexpr std::string_view summary = "!CrossWorkingSet: ";
            if (rest.starts_with(summary)) {
                const auto entry = rest.substr(summary.size());
                const auto colon = entry.find(':');
                const auto permille = number<unsigned>(entry.substr(0, colon));
                const auto count = colon == std::string_view::npos
                    ? std::nullopt : number<std::uint64_t>(entry.substr(colon + 1));
                if (!roots.empty() || !permille || *permille == 0 || *permille > 1000 ||
                    !count || !profile.probe_working_set.try_emplace(*permille, *count).second) {
                    fail("expected one '!CrossWorkingSet: PERMILLE:COUNT' per percentile before the records");
                }
                continue;
            }
            // NAME:TOTAL:HEAD
            const auto last = rest.rfind(':');
            const auto middle = last == std::string_view::npos || last == 0
                ? std::string_view::npos : rest.rfind(':', last - 1);
            const auto name = middle == std::string_view::npos
                ? std::string_view{} : rest.substr(0, middle);
            const auto total = middle == std::string_view::npos
                ? std::nullopt : number<std::uint64_t>(rest.substr(middle + 1, last - middle - 1));
            const auto head = last == std::string_view::npos
                ? std::nullopt : number<std::uint64_t>(rest.substr(last + 1));
            open.clear();
            if (name.empty() || name.find(' ') != std::string_view::npos || !total || !head) {
                fail("expected a function record 'NAME:TOTAL:HEAD'");
                continue;
            }
            auto& root = roots.emplace_back();
            root.record.name = name;
            root.record.total = *total;
            root.record.head = *head;
            root.line = number_of_line;
            open.push_back(&root);
            continue;
        }
        if (open.empty()) {
            fail("a body line before any function record");
            continue;
        }
        if (depth > open.size()) {
            fail("a line indented deeper than the record it continues");
            continue;
        }
        open.resize(depth);
        auto& occurrence = *open.back();
        auto& parent = occurrence.record;
        if (rest.front() == '!') {
            const auto colon = rest.find(':');
            const auto key = rest.substr(0, colon);
            const auto value = colon != std::string_view::npos && rest.substr(colon).starts_with(": ")
                ? rest.substr(colon + 2) : std::string_view{};
            if (key == "!CrossProbeVersion") {
                if (depth != 1 || occurrence.version || value != "1")
                    fail("expected one top-level '!CrossProbeVersion: 1'");
                else occurrence.version = probe_version;
            } else if (key == "!CrossFunctionId") {
                if (occurrence.identity_line) fail("duplicate '!CrossFunctionId' in one record");
                else {
                    occurrence.identity_line = number_of_line;
                    parent.identity = value;
                }
            } else if (key == "!CFGChecksum") {
                occurrence.checksum = number<std::uint64_t>(value);
                occurrence.bad_checksum |= occurrence.checksum_seen || !occurrence.checksum;
                occurrence.checksum_seen = true;
            }
            continue;
        }
        // OFFSET[.DISCRIMINATOR]: then COUNT [NAME:COUNT ...] or NAME:TOTAL
        const auto colon = rest.find(": ");
        if (colon == std::string_view::npos) {
            fail("expected 'OFFSET[.DISCRIMINATOR]: ' at the start of a body line");
            continue;
        }
        const auto position = rest.substr(0, colon);
        const auto dot = position.find('.');
        const auto offset = number<std::uint32_t>(position.substr(0, dot));
        const auto discriminator = dot == std::string_view::npos
            ? std::optional<std::uint32_t>(0)
            : number<std::uint32_t>(position.substr(dot + 1));
        if (!offset || !discriminator) {
            fail("expected a line offset and an optional '.DISCRIMINATOR'");
            continue;
        }
        occurrence.zero_fingerprint |= dot != std::string_view::npos && !*discriminator;
        const Key key{*offset, *discriminator};
        std::vector<std::string_view> items;
        for (auto remaining = rest.substr(colon + 2);;) {
            const auto space = remaining.find(' ');
            items.push_back(remaining.substr(0, space));
            if (space == std::string_view::npos) break;
            remaining = remaining.substr(space + 1);
        }
        if (std::any_of(items.begin(), items.end(),
                        [](std::string_view item) { return item.empty(); })) {
            fail("items of a body line are separated by single spaces");
            continue;
        }
        if (const auto samples = number<std::uint64_t>(items.front())) {
            // Call targets and their counts may follow.
            if (!std::all_of(items.begin() + 1, items.end(),
                             [](std::string_view item) { return named_count(item).has_value(); })) {
                fail("expected call targets 'NAME:COUNT' after a line's count");
                continue;
            }
            if (!add(parent.lines[key], *samples)) fail("a count overflows 64 bits");
            for (auto item = items.begin() + 1; item != items.end(); ++item) {
                const auto target = named_count(*item);
                auto& count = parent.calls[key][std::string(target->first)];
                if (!add(count, target->second)) fail("a count overflows 64 bits");
            }
            continue;
        }
        const auto call = named_count(items.front());
        if (!call || items.size() != 1) {
            fail("expected a count, or an inlined call 'NAME:TOTAL'");
            continue;
        }
        auto& child = occurrence.children.emplace_back();
        child.line = number_of_line;
        child.record.name = call->first;
        child.record.site = key;
        child.record.total = call->second;
        open.push_back(&child);
    }
    if (!valid) return std::nullopt;

    const auto finish = [&](auto&& self, Occurrence& item, bool probed) -> void {
        auto& record = item.record;
        // A trailing version on the root determines the grammar of the whole tree.
        if (item.identity_line && !(probed ? probe_token(record.identity) : line_identity(record.identity))) {
            number_of_line = item.identity_line;
            fail(probed ? "expected a probe token in '!CrossFunctionId: ID'"
                        : "expected a symbol or '@FILE/NAME' with %HH escapes in '!CrossFunctionId: ID'");
        }
        number_of_line = item.line;
        if (probed) {
            if (record.identity.empty() || !item.checksum || item.bad_checksum)
                fail("a probe record requires one function identity and CFG checksum");
            decltype(record.lines) counts;
            for (const auto& [key, count] : record.lines) {
                if (key.discriminator) record.fingerprints.emplace(key.offset, key.discriminator);
                if (!add(counts[{key.offset, 0}], count)) fail("a count overflows 64 bits");
            }
            record.lines = std::move(counts);
            decltype(record.calls) targets;
            for (auto& [key, named] : record.calls) targets[{key.offset, 0}].merge(named);
            record.calls = std::move(targets);
            if (item.zero_fingerprint || record.lines.contains({0, 0}) ||
                std::ranges::any_of(item.children, [](const auto& child) {
                    return !child.record.site.offset || child.record.site.discriminator;
                })) fail("probe keys are positive integers, a block's with an optional positive '.FINGERPRINT'");
            if (!probe_token(record.name) ||
                std::ranges::any_of(record.calls, [](const auto& line) {
                    return std::ranges::any_of(line.second, [](const auto& target) {
                        return !probe_token(target.first);
                    });
                })) fail("invalid function or target token in probe record");
            record.checksum = item.checksum.value_or(0);
        } else if (matching == LineMatching::LinkName) record.identity.clear();
        for (auto& child : item.children) {
            self(self, child, probed);
            Record occurrence;
            occurrence.inlined.push_back(std::move(child.record));
            number_of_line = child.line;
            if (!merge(record, std::move(occurrence))) fail("a count overflows 64 bits");
        }
    };
    for (auto& root : roots) {
        finish(finish, root, root.version.has_value());
        auto& record = root.record;
        auto& destination = root.version ? profile.probes[record.identity][record.checksum]
            : record.identity.empty() ? profile.functions[record.name] : profile.identified[record.identity];
        number_of_line = root.line;
        if (destination.name.empty()) destination = std::move(record);
        else if (!merge(destination, std::move(record))) fail("a count overflows 64 bits");
    }
    if (profile.probes.empty() && !profile.probe_working_set.empty())
        fail("a Cross working-set summary requires probe records");
    if (!valid) return std::nullopt;
    if (!profile.probes.empty()) profile.probe_signature = probe_signature(profile);
    return profile;
}

std::optional<Profile> read(const std::filesystem::path& path, Diagnostics& diagnostics,
                            LineMatching matching) {
    const auto text = read_input_file(path, "sample profile", diagnostics);
    if (!text) return std::nullopt;
    return parse(*text, path.string(), diagnostics, matching);
}

} // namespace cross::sample
