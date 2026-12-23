// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Sample profiles in LLVM's text format (Clang's -fprofile-sample-use), the
// subset that doc/invoke.md describes: execution counts of source lines,
// keyed by a line's offset from its function's declaration line and a
// discriminator, per function and per inlined call site.

#include "common/diagnostic.hpp"
#include "common/probe_map.hpp"

#include <compare>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cross::sample {

[[nodiscard]] std::string escape_token(std::string_view text);
[[nodiscard]] std::string_view local_symbol(std::string_view symbol);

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
    // The calls that each line makes, by callee link name (a profile's
    // call targets, which name the callees of indirect calls too).
    std::map<Key, std::map<std::string, std::uint64_t, std::less<>>> calls;
    std::string identity{};
    std::uint64_t checksum{};
    // What the code of a block probe does, by probe ID.
    std::map<std::uint32_t, std::uint32_t> fingerprints{};

    [[nodiscard]] std::optional<std::uint64_t> count(Key key) const;
    // How often the code on line `offset` ran where the line has no count of
    // its own but calls on it were inlined: the entries of the most entered
    // of them.
    [[nodiscard]] std::optional<std::uint64_t> inlined_entries(std::uint32_t offset) const;
    // The record of `callee` inlined at `site`, if any.
    [[nodiscard]] const Record* inlined_at(Key site, std::string_view callee,
                                           std::string_view callee_id = {}) const;
    [[nodiscard]] bool matches(std::string_view symbol, std::string_view id) const {
        return identity.empty() ? name == symbol : identity == id;
    }
    // How often the record's code was entered: its head count, or, for an
    // inlined call, which has none, the count of its first line (or of
    // the inlined call that comes first), as LLVM estimates it; at least
    // one when anything counts.
    [[nodiscard]] std::uint64_t entries() const;
    // How often the code on line `offset` called `callee`: what its call
    // targets give the callee, or else the line's largest count, an
    // inlined call of the callee there counting its entries. Zero when
    // the line never ran.
    [[nodiscard]] std::uint64_t calls_on(std::uint32_t offset, std::string_view callee,
                                         std::string_view callee_id = {}) const;
    [[nodiscard]] const Record* inline_probe(std::uint32_t call, const ProbeFunction& callee) const;
    [[nodiscard]] std::optional<std::uint64_t> probe_call(std::uint32_t call,
                                                         const ProbeFunction& callee) const;
};

// Source offsets before optimization, independent of block numbering.
struct BodyLines {
    std::uint32_t end{};
    std::set<std::uint32_t> code;
    std::set<std::pair<std::uint32_t, std::string_view>> calls;
    std::set<std::pair<std::uint32_t, std::string_view>> call_ids{};

    [[nodiscard]] bool stale(const Record& record) const;
};

struct BlockCount {
    std::uint64_t executions{};
    // A local sample supplies the count. Otherwise flow supplies it.
    bool observed{};
    // A recovered inline sample used only by cold partitioning.
    std::uint64_t partition_hint{};
    // A sampled call entered an inline body without a profile.
    bool unprofiled{};
};

// Fit block counts on the reachable CFG for hot/cold partitioning.
[[nodiscard]] std::vector<std::uint64_t> conserve_block_counts(
    std::uint32_t entry, std::span<const std::vector<std::uint32_t>> successors,
    std::span<const BlockCount> samples);

struct Profile {
    std::map<std::string, Record, std::less<>> functions;
    std::map<std::string, Record, std::less<>> identified;
    std::map<std::string, std::map<std::uint64_t, Record>, std::less<>> probes;
    std::map<unsigned, std::uint64_t> probe_working_set;
    std::uint64_t probe_signature{};

    [[nodiscard]] const Record* find(std::string_view name, std::string_view id = {}) const;
    [[nodiscard]] const Record* find_probe(const ProbeFunction& function) const;
    // The record of another version of FUNCTION that can still be matched by
    // its fingerprints; of several the one that counts most.
    [[nodiscard]] const Record* stale_probe(const ProbeFunction& function) const;
    // The smallest of the largest line counts that together hold
    // `permille` thousandths of all counts (LLVM's and GCC's working set,
    // whose 990 marks hot code); zero for an empty profile.
    [[nodiscard]] std::uint64_t working_set_count(unsigned permille) const;
};

[[nodiscard]] std::uint64_t working_set_count(std::vector<std::uint64_t> counts, unsigned permille);

// The fingerprint of a call probe: its callee.
[[nodiscard]] std::uint32_t call_fingerprint(std::string_view identity);

// The probes of a function in the order of their IDs, which start at one.
struct ProbeShape {
    struct Probe {
        std::uint32_t fingerprint{};
        bool call{};
        friend auto operator<=>(const Probe&, const Probe&) = default;
    };
    ProbeFunction function;
    std::vector<Probe> probes;
};

using ProbeShapes = std::map<std::string_view, const ProbeShape*, std::less<>>;

// RECORD under the probe IDs that SHAPE's function has now. A record of
// another version matches by the longest common subsequence of the
// fingerprints, by those that occur once on each side, and between two
// matched neighbours at an unchanged distance by position; nothing if less
// than half of its counts find their probe. SHAPES do the same for the calls
// that RECORD inlined.
[[nodiscard]] std::optional<Record> match_probes(const Record& record, const ProbeShape& shape,
                                                 const ProbeShapes& shapes);

// Ordinary object symbols give the linker only the link name.
enum class LineMatching { FunctionId, LinkName };

// Parses `text`, read from `path`; reports malformed lines at path:line and
// returns nullopt when there are any. Records of one function that occurs
// more than once add up.
[[nodiscard]] std::optional<Profile> parse(std::string_view text, std::string_view path,
                                           Diagnostics& diagnostics,
                                           LineMatching matching = LineMatching::FunctionId);

// Reads and parses the file at `path`.
[[nodiscard]] std::optional<Profile> read(const std::filesystem::path& path,
                                          Diagnostics& diagnostics,
                                          LineMatching matching = LineMatching::FunctionId);

} // namespace cross::sample
