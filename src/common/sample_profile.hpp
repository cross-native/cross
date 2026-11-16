// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Sample profiles in LLVM's text format (Clang's -fprofile-sample-use), the
// subset that doc/invoke.md describes: execution counts of source lines,
// keyed by a line's offset from its function's declaration line and a
// discriminator, per function and per inlined call site.

#include "common/diagnostic.hpp"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cross::sample {

// A line relative to its function's declaration line, and the path
// discriminator that tells blocks on that line apart.
struct Key {
    std::uint32_t offset{};
    std::uint32_t discriminator{};
    friend auto operator<=>(const Key&, const Key&) = default;
};

// The counts of one function, or of one call that a function inlined.
struct Record {
    // The link name of the function, or of the inlined callee.
    std::string name;
    // Where the parent record called an inlined callee.
    Key site;
    std::uint64_t total{};
    std::uint64_t head{};
    std::map<Key, std::uint64_t> lines;
    std::vector<Record> inlined;
    // The calls that the record's lines make, by callee link name (a
    // profile's call targets, which name the callees of indirect calls
    // too).
    std::map<std::string, std::uint64_t, std::less<>> calls;

    [[nodiscard]] std::optional<std::uint64_t> count(Key key) const;
    // The record of `callee` inlined at `site`, if any.
    [[nodiscard]] const Record* inlined_at(Key site, std::string_view callee) const;
};

struct Profile {
    std::map<std::string, Record, std::less<>> functions;

    [[nodiscard]] const Record* find(std::string_view name) const;
};

// Parses `text`, read from `path`; reports malformed lines at path:line and
// returns nullopt when there are any. Records of one function that occurs
// more than once add up.
[[nodiscard]] std::optional<Profile> parse(std::string_view text, std::string_view path,
                                           Diagnostics& diagnostics);

// Reads and parses the file at `path`.
[[nodiscard]] std::optional<Profile> read(const std::filesystem::path& path,
                                          Diagnostics& diagnostics);

} // namespace cross::sample
