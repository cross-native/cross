// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/temporal_profile.hpp"

#include "common/compression.hpp"

#include <algorithm>
#include <charconv>
#include <iomanip>
#include <sstream>
#include <tuple>

namespace cross::sample {
namespace {

template<class T>
bool number(std::istream& input, T& out) {
    std::string word;
    if (!(input >> word)) return false;
    const auto end = word.data() + word.size();
    const auto parsed = std::from_chars(word.data(), end, out);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

} // namespace

std::optional<TemporalProfile> read_temporal(const std::filesystem::path& path, Diagnostics& diagnostics) {
    auto contents = read_input_file(path, "temporal profile", diagnostics);
    if (!contents) return {};
    std::istringstream input(std::move(*contents));
    TemporalProfile profile;
    using SourceKey = std::tuple<std::string, std::uint32_t, std::uint32_t>;
    std::map<SourceKey, std::size_t> source_ids;
    std::map<std::string, std::uint64_t, std::less<>> denominators;
    bool header = false;
    std::size_t lineno = 0;
    const auto fail = [&](std::string_view why) -> std::optional<TemporalProfile> {
        diagnostics.command_error(path.string() + ":" + std::to_string(lineno) + ": " + std::string(why));
        return {};
    };
    for (std::string text; std::getline(input, text);) {
        ++lineno;
        std::istringstream in(text);
        std::string kind;
        if (!(in >> kind) || kind.starts_with('#')) continue;
        std::size_t id{}, other{};
        if (!header) {
            std::string version;
            if (kind != "temporal" || !(in >> version) || version != "1") return fail("expected temporal 1");
            header = true;
        } else if (kind == "piece") {
            TemporalPiece piece;
            if (!number(in, id) || id != profile.pieces.size() || !number(in, piece.visits) ||
                !(in >> std::quoted(piece.function)) || piece.function.empty()) return fail("invalid temporal piece");
            if (in >> std::ws && !in.eof()) {
                Key key;
                if (!number(in, key.offset) || !number(in, key.discriminator)) return fail("invalid source line key");
                if (!source_ids.emplace(SourceKey{piece.function, key.offset, key.discriminator}, id).second)
                    return fail("duplicate temporal source key");
                piece.line = key;
            }
            profile.pieces.push_back(std::move(piece));
            profile.edges.emplace_back();
        } else if (kind == "range" || kind == "relative" || kind == "location") {
            if (kind != "location") {
                if (!number(in, id) || id >= profile.pieces.size() || profile.pieces[id].line)
                    return fail("invalid temporal range endpoint");
            } else {
                std::string name;
                Key key;
                if (!(in >> std::quoted(name)) || name.empty() || !number(in, key.offset) ||
                    !number(in, key.discriminator)) return fail("invalid temporal location");
                const auto found = source_ids.find({name, key.offset, key.discriminator});
                id = found == source_ids.end() ? profile.pieces.size() : found->second;
            }
            TemporalRange r;
            if (!number(in, r.body_size) || !number(in, r.offset) || !number(in, r.length) ||
                !r.length || r.offset >= r.body_size || r.length > r.body_size - r.offset)
                return fail("invalid temporal range");
            if (id < profile.pieces.size()) {
                auto& piece = profile.pieces[id];
                r.relative = kind == "relative";
                const auto denominator = r.relative ? r.body_size : 0;
                auto [prior, fresh] = denominators.emplace(piece.function, denominator);
                if (!fresh && prior->second != denominator)
                    return fail("inconsistent temporal coordinate system for " + piece.function);
                piece.ranges.push_back(r);
            }
        } else if (kind == "edge") {
            std::uint64_t count{};
            if (!number(in, id) || !number(in, other) || !number(in, count) || id >= profile.pieces.size() ||
                other >= profile.pieces.size() || id == other) return fail("invalid temporal edge");
            profile.edges[id].emplace_back(other, count);
            profile.edges[other].emplace_back(id, count);
        } else {
            return fail("unknown temporal record");
        }
        std::string extra;
        if (in >> extra) return fail("unexpected temporal profile field");
    }
    if (!input.eof()) return fail("error reading temporal profile");
    if (!header) return fail("expected temporal 1");
    for (auto& row : profile.edges) {
        std::sort(row.begin(), row.end());
        for (std::size_t i = 1; i < row.size(); ++i)
            if (row[i - 1].first == row[i].first) return fail("duplicate temporal edge");
    }
    // Overlapping keys would assign a fetch to two graph vertices.
    using Interval = std::pair<std::uint64_t, std::uint64_t>;
    std::map<std::string_view, std::map<std::uint64_t, std::vector<Interval>>> intervals;
    for (const auto& piece : profile.pieces) {
        auto& bodies = intervals[piece.function];
        if (piece.ranges.empty() && !piece.line) bodies[0].emplace_back(0, 1);
        for (const auto& r : piece.ranges) bodies[r.body_size].emplace_back(r.offset, r.offset + r.length);
    }
    for (auto& [name, bodies] : intervals) {
        if (bodies.contains(0) && bodies.size() > 1) return fail("whole and partial pieces for " + std::string(name));
        for (auto& [size, spans] : bodies) {
            std::sort(spans.begin(), spans.end());
            for (std::size_t i = 1; i < spans.size(); ++i)
                if (spans[i].first < spans[i - 1].second) return fail("overlapping ranges for " + std::string(name));
        }
    }
    return profile;
}

} // namespace cross::sample
