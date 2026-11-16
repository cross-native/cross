// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/sample_profile.hpp"

#include "common/uint128.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>

namespace cross::sample {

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

const Record* Record::inlined_at(Key at, std::string_view callee) const {
    for (const auto& record : inlined) {
        if (record.site == at && record.name == callee) return &record;
    }
    return nullptr;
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

std::uint64_t Record::calls_on(std::uint32_t offset, std::string_view callee) const {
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
        if (record.site.offset == offset && record.name == callee)
            count = std::max(count, record.entries());
    }
    return count;
}

const Record* Profile::find(std::string_view name) const {
    const auto found = functions.find(name);
    return found == functions.end() ? nullptr : &found->second;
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

} // namespace

std::optional<Profile> parse(std::string_view text, std::string_view path,
                             Diagnostics& diagnostics) {
    Profile profile;
    bool valid = true;
    // The records that a line may belong to, by depth: a body line indented
    // by d spaces belongs to the record at depth d - 1.
    std::vector<Record*> open;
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
            auto& record = profile.functions[std::string(name)];
            record.name = std::string(name);
            if (!add(record.total, *total) || !add(record.head, *head)) {
                fail("a count overflows 64 bits");
            }
            open.push_back(&record);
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
        auto& parent = *open.back();
        // LLVM's metadata lines, such as !CFGChecksum, carry nothing that
        // Cross reads.
        if (rest.front() == '!') continue;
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
        auto found = std::find_if(parent.inlined.begin(), parent.inlined.end(),
                                  [&](const Record& record) {
                                      return record.site == key && record.name == call->first;
                                  });
        if (found == parent.inlined.end()) {
            parent.inlined.push_back(Record{std::string(call->first), key, 0, 0, {}, {}, {}});
            found = parent.inlined.end() - 1;
        }
        if (!add(found->total, call->second)) fail("a count overflows 64 bits");
        open.push_back(&*found);
    }
    if (!valid) return std::nullopt;
    return profile;
}

std::optional<Profile> read(const std::filesystem::path& path, Diagnostics& diagnostics) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        diagnostics.command_error("cannot read sample profile '" + path.string() + "'");
        return std::nullopt;
    }
    std::ostringstream text;
    text << stream.rdbuf();
    return parse(text.str(), path.string(), diagnostics);
}

} // namespace cross::sample
