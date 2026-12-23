// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/control_flow.hpp"
#include "common/sample_profile.hpp"

#include <cstdint>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace cross;

bool expect(bool condition, std::string_view message) {
    if (!condition) std::cerr << "sample profile test failed: " << message << '\n';
    return condition;
}

struct Parsed {
    std::optional<sample::Profile> profile;
    std::string messages;
};

Parsed parse(std::string_view text, sample::LineMatching matching = sample::LineMatching::FunctionId) {
    std::ostringstream stream;
    Diagnostics diagnostics(stream);
    auto profile = sample::parse(text, "test.prof", diagnostics, matching);
    return {std::move(profile), stream.str()};
}

// A malformed profile is rejected with a diagnostic at `position`.
bool rejects(std::string_view text, std::string_view position) {
    const auto parsed = parse(text);
    return !parsed.profile && parsed.messages.find(position) != std::string::npos;
}

struct Id {
    std::uint32_t value{};
};

std::vector<std::uint64_t> infer(const std::vector<std::vector<Id>>& successors,
                                 const std::vector<std::optional<std::uint64_t>>& known) {
    return infer_block_counts(
        successors.size(),
        [&](std::uint32_t block) -> const std::vector<Id>& { return successors[block]; },
        known);
}

} // namespace

int main() {
    bool ok = true;

    {
        sample::BodyLines body{7, {2, 3, 5, 6}, {{2, "emit"}}};
        sample::Record record;
        record.lines = {{{0, 0}, 100}, {{2, 0}, 1}, {{3, 0}, 1},
                        {{8, 0}, 1}, {{8, 1}, 1}, {{9, 0}, 0}};
        ok = expect(!body.stale(record), "a single stray offset with discriminators") && ok;
        record.lines[{9, 0}] = 1;
        ok = expect(body.stale(record), "half the code and half the samples match") && ok;
        record.lines[{3, 1}] = 100;
        ok = expect(body.stale(record), "count matched offsets only once") && ok;
        record.lines[{5, 0}] = 1;
        body.code.insert(7);
        body.code.insert(4);
        ok = expect(!body.stale(record), "a majority of the samples match") && ok;
        record.lines.erase({5, 0});
        body.code = {2, 3, 5};
        ok = expect(!body.stale(record), "a majority of the code is covered") && ok;
        body.code.insert(6);
        record.lines.erase({9, 0});
        record.lines[{7, 0}] = 1;
        ok = expect(!body.stale(record), "a closing brace is inside the body") && ok;
        record.lines[{9, 0}] = 1;
        record.calls[{2, 1}]["other"] = 1;
        record.calls[{3, 0}]["emit"] = 1;
        ok = expect(body.stale(record), "different target or different call offset") && ok;
        record.calls[{2, 1}]["emit"] = 1;
        ok = expect(!body.stale(record), "matching direct call") && ok;
        record.calls.clear();
        auto& child = record.inlined.emplace_back();
        child.name = "emit";
        child.site = {2, 1};
        child.total = 9;
        ok = expect(!body.stale(record), "matching inline call") && ok;
        child.identity = "@inc%2Fio.x/emit";
        ok = expect(body.stale(record), "an identified child cannot confirm a stale link name") && ok;
        body.call_ids.emplace(2, child.identity);
        child.name = "emit.4";
        ok = expect(!body.stale(record), "matching inline identity") && ok;
    }

    {
        const auto parsed = parse("space::read:2712:339\n"
                                  " 2: 11 space::helper:7 space::fallback:4\n"
                                  "space::helper:7:7\n");
        const auto* read = parsed.profile ? parsed.profile->find("space::read") : nullptr;
        ok = expect(read && read->total == 2712 && read->head == 339 &&
                    read->calls_on(2, "space::helper") == 7 &&
                    read->calls_on(2, "space::fallback") == 4,
                    "qualified names in headers and call targets") && ok;
    }

    {
        const auto parsed = parse(
            "old.4:9:4\n 1: 4 helper.1:3\n 2.1: helper.1:5\n  0: 5\n"
            "  !CrossFunctionId: @inc%2Fio.x/io%3A%3Aput\n !CrossFunctionId: @unit.x/run\n"
            "new.8:6:2\n !CrossFunctionId: @unit.x/run\n 2.1: helper.6:4\n"
            "  !CrossFunctionId: @inc%2Fio.x/io%3A%3Aput\n  0: 4\n 1: 2\n"
            " 2.1: helper.1:7\n  0: 7\n"
            "another:11:11\n 0: 11\n !CrossFunctionId: entry\n");
        ok = expect(parsed.profile.has_value(), parsed.messages) && ok;
        if (parsed.profile) {
            const auto& profile = *parsed.profile;
            const auto* root = profile.find("new.9", "@unit.x/run");
            constexpr auto id = "@inc%2Fio.x/io%3A%3Aput";
            ok = expect(root && root->total == 15 && root->head == 6 && root->count({1, 0}) == 6 &&
                            !profile.find("old.4") && !profile.find("new.8", "@other.x/run") &&
                            profile.find("entry", "entry") && profile.working_set_count(1) == 11,
                        "identified roots merge independently of the display name") && ok;
            const auto* child = root ? root->inlined_at({2, 1}, "helper.7", id) : nullptr;
            ok = expect(child && child->count({0, 0}) == 9 && root->inlined.size() == 2 &&
                            !root->inlined_at({2, 0}, "helper.7", id) &&
                            !root->inlined_at({2, 1}, "helper.6") &&
                            root->calls_on(2, "helper.7", id) == 9 &&
                            root->calls_on(2, "helper.1") == 7 &&
                            root->calls_on(1, "helper.1") == 3 && root->calls_on(1, "helper.7", id) == 6,
                        "line identities select inline records, targets still use link names") && ok;
        }
        ok = expect(sample::escape_token("Az_0-./:% \xc3\xa9") == "Az_0-.%2F%3A%25%20%C3%A9",
                    "escape each byte of a token") && ok;
        for (const auto* bad : {"", "@", "@file", "@/f", "@file/", "@a/b/c", "a/b", "a b", "a::b",
                                "@file/x%", "@file/%2", "@file/%2f", "%GG", "%41"}) {
            const auto text = std::string("f:1:1\n 1: g:1\n  0: 1\n  !CrossFunctionId: ") + bad + "\n";
            ok = expect(rejects(text, "test.prof:4"), "malformed line identity") && ok;
        }
        ok = expect(rejects("f:1:1\n !CrossFunctionId: f\n 1: g:2\n  !CrossFunctionId: g\n"
                            " !CrossFunctionId: f\n", "test.prof:5"),
                    "duplicate identity after nested records") && ok;
        ok = expect(parse("f:1:1\n 1: 1\n !CrossFunctionId: @unit@group/f\n"
                          " !CFGChecksum: 3\n !CrossProbeVersion: 1\n").profile.has_value(),
                    "a trailing version selects the probe grammar") && ok;
        const auto linked = parse("f.1:1:1\n 1: g.2:1\n  !CrossFunctionId: @h/g\n !CrossFunctionId: @h/f\n"
                                  "f.2:2:2\n !CrossFunctionId: @h/f\n", sample::LineMatching::LinkName);
        const auto* f = linked.profile ? linked.profile->find("f.1") : nullptr;
        ok = expect(f && f->head == 1 && f->inlined_at({1, 0}, "g.2") && linked.profile->find("f.2"),
                    "linker keeps separate line records for ordinary object symbols") && ok;
    }

    // Bodies, discriminators, call targets, nested inlined calls, metadata,
    // and a second record of one function adding up.
    {
        const auto parsed = parse(
            "main:500:10\n"
            " 0: 10\n"
            " 2: 100 helper:60 other:40\n"
            " 2.1: 40\n"
            " !CFGChecksum: 1234\n"
            " 3: inlined:90\n"
            "  1: 30\n"
            "  1.2: 20\n"
            "  4: deeper:5\n"
            "   0: 5\n"
            " 6: 10\n"
            "helper:60:60\n"
            " 0: 60\n"
            "main:5:1\n"
            " 0: 1\n");
        ok = expect(parsed.profile.has_value(), "a valid profile was rejected:\n" + parsed.messages) && ok;
        if (parsed.profile) {
            const auto* main = parsed.profile->find("main");
            ok = expect(main && main->total == 505 && main->head == 11,
                        "the totals of a function's two records do not add up") && ok;
            ok = expect(main && main->count({0, 0}) == 11 && main->count({2, 0}) == 100 &&
                            main->count({2, 1}) == 40 && main->count({6, 0}) == 10 &&
                            !main->count({4, 0}),
                        "body counts by offset and discriminator") && ok;
            const auto* inlined = main ? main->inlined_at({3, 0}, "inlined") : nullptr;
            ok = expect(inlined && inlined->total == 90 && inlined->count({1, 0}) == 30 &&
                            inlined->count({1, 2}) == 20,
                        "a nested inlined record") && ok;
            const auto* deeper = inlined ? inlined->inlined_at({4, 0}, "deeper") : nullptr;
            ok = expect(deeper && deeper->count({0, 0}) == 5, "a doubly nested record") && ok;
            ok = expect(main && !main->inlined_at({3, 1}, "inlined") &&
                            !main->inlined_at({3, 0}, "helper"),
                        "an inlined record found at another site or under another name") && ok;
            ok = expect(parsed.profile->find("helper") && !parsed.profile->find("missing"),
                        "records by name") && ok;
            // A line's call targets give a callee's calls on it; a line
            // without them counts its largest count, and an inlined call of
            // the callee there its entries, the count of its first line.
            ok = expect(main && main->calls_on(2, "helper") == 60 &&
                            main->calls_on(2, "other") == 40 &&
                            main->calls_on(2, "absent") == 100 &&
                            main->calls_on(3, "inlined") == 30 &&
                            main->calls_on(6, "helper") == 10 &&
                            main->calls_on(5, "helper") == 0,
                        "the calls of a callee on a line") && ok;
            ok = expect(main && main->entries() == 11 && inlined && inlined->entries() == 30 &&
                            deeper && deeper->entries() == 5,
                        "the entries of a function and of its inlined calls") && ok;
            // A line without a count of its own counts the entries of the
            // calls inlined on it.
            ok = expect(main && main->inlined_entries(3) == 30 && !main->inlined_entries(2) &&
                            !main->inlined_entries(5),
                        "the count of a line that only inlined calls") && ok;
        }
    }
    // The working set: the smallest of the largest counts that hold a share
    // of all counts.
    {
        const auto parsed = parse(
            "hot:1000:10\n"
            " 1: 900\n"
            " 2: 90\n"
            " 3: 9\n"
            " 4: 1\n");
        ok = expect(parsed.profile && parsed.profile->working_set_count(900) == 900 &&
                        parsed.profile->working_set_count(990) == 90 &&
                        parsed.profile->working_set_count(999) == 9 &&
                        parsed.profile->working_set_count(1000) == 1,
                    "the counts of a profile's working sets") && ok;
        const auto empty = parse("");
        ok = expect(empty.profile && empty.profile->working_set_count(990) == 0,
                    "the working set of an empty profile") && ok;
    }
    // A profile may name functions that a compilation does not define.
    ok = expect(parse("absent:1:1\n 0: 1\n").profile.has_value(),
                "a record of an unknown function was rejected") && ok;
    // Malformed input, with the line of the error.
    ok = expect(rejects("main:1\n", "test.prof:1"), "a header without a head count") && ok;
    ok = expect(rejects("main:1:x\n", "test.prof:1"), "a header with a non-numeric count") && ok;
    ok = expect(rejects(" 0: 1\n", "test.prof:1"), "a body line before any record") && ok;
    ok = expect(rejects("f:1:1\n 0: 1\n   1: 1\n", "test.prof:3"), "a line indented too deep") && ok;
    ok = expect(rejects("f:1:1\n 0 1\n", "test.prof:2"), "a body line without a colon") && ok;
    ok = expect(rejects("f:1:1\n x: 1\n", "test.prof:2"), "a non-numeric offset") && ok;
    ok = expect(rejects("f:1:1\n 1.x: 1\n", "test.prof:2"), "a non-numeric discriminator") && ok;
    ok = expect(rejects("f:1:1\n 1: 1  g:2\n", "test.prof:2"), "two spaces between items") && ok;
    ok = expect(rejects("f:1:1\n 1: 1 g\n", "test.prof:2"), "a call target without a count") && ok;
    ok = expect(rejects("f:1:1\n 1: g:2 h:3\n", "test.prof:2"), "an inlined call with more items") && ok;
    ok = expect(rejects("f:1:1\n 1: 99999999999999999999\n", "test.prof:2"),
                "a count beyond 64 bits") && ok;
    ok = expect(rejects("f:1:1\n 0: 1\n  \n", "test.prof:3"), "a line of spaces only") && ok;

    {
        const auto parsed = parse(
            "f:100:100\n 0: 100\n !CFGChecksum: ignored legacy metadata\n"
            "f:40:10\n 1: 10\n 2: 0\n 4: g:3\n"
            "  1: 3\n  !CrossFunctionId: @unit/g\n  !CFGChecksum: 9\n"
            " !CrossProbeVersion: 1\n !CrossFunctionId: f\n !CFGChecksum: 7\n"
            "f:20:5\n 1: 5\n 4: g:4\n"
            "  1: 4\n  !CrossFunctionId: @unit/g\n  !CFGChecksum: 10\n"
            " !CrossProbeVersion: 1\n !CrossFunctionId: f\n !CFGChecksum: 7\n"
            "f:1:1\n 1: 1\n"
            " !CrossProbeVersion: 1\n !CrossFunctionId: f\n !CFGChecksum: 8\n");
        ok = expect(parsed.profile.has_value(), parsed.messages) && ok;
        if (parsed.profile) {
            const auto& profile = *parsed.profile;
            const auto* root = profile.find_probe({"f", "f", 7, true});
            const auto* other = profile.find_probe({"f", "f", 8, true});
            ok = expect(profile.find("f") && profile.find("f")->head == 100 &&
                            root && root->head == 15 && root->count({1, 0}) == 15 &&
                            root->count({2, 0}) == 0 && !root->count({3, 0}) &&
                            other && other->head == 1 && !profile.find_probe({"f", "f", 9, true}),
                        "probe variants, legacy coexistence, explicit zero, and missing counts") && ok;
            ok = expect(root && root->probe_call(4, {"g", "@unit/g", 9, true}) == 3 &&
                            root->probe_call(4, {"g", "@unit/g", 10, true}) == 4 &&
                            !root->probe_call(4, {"g", "@unit/g", 11, true}) &&
                            !root->probe_call(4, {"g", "@other/g", 9, true}),
                        "inline records merge only for the same caller, call, callee and checksum") && ok;
        }
    }
    ok = expect(rejects("f:1:1\n !CrossProbeVersion: 2\n", "test.prof:2"),
                "unknown probe version") && ok;
    ok = expect(rejects("f:1:1\n !CrossProbeVersion: 1\n !CFGChecksum: 3\n", "test.prof:1"),
                "missing probe identity") && ok;
    ok = expect(rejects("f:1:1\n 1.0: 1\n !CrossProbeVersion: 1\n"
                        " !CrossFunctionId: f\n !CFGChecksum: 3\n", "test.prof:1"),
                "probe key with a zero fingerprint") && ok;
    ok = expect(rejects("f:1:1\n 1.5: g:1\n  1: 1\n  !CrossFunctionId: g\n  !CFGChecksum: 4\n"
                        " !CrossProbeVersion: 1\n !CrossFunctionId: f\n !CFGChecksum: 3\n", "test.prof:1"),
                "an inlined call with a fingerprint") && ok;
    ok = expect(rejects("f:1:1\n !CrossProbeVersion: 1\n !CrossFunctionId: f\n"
                        " !CFGChecksum: 3\n !CFGChecksum: 4\n", "test.prof:1"),
                "conflicting probe checksums") && ok;
    {
        const std::string record =
            "f:10:1\n 1: 1\n !CrossProbeVersion: 1\n !CrossFunctionId: f\n !CFGChecksum: 3\n";
        const auto implicit = parse(record);
        const auto explicit_summary = parse("!CrossWorkingSet: 990:1547\n" + record);
        ok = expect(implicit.profile && explicit_summary.profile &&
                        explicit_summary.profile->probe_working_set.at(990) == 1547 &&
                        implicit.profile->probe_signature != explicit_summary.profile->probe_signature,
                    "a producer can supply a common probe working-set threshold") && ok;
        ok = expect(rejects("!CrossWorkingSet: 990:4\n!CrossWorkingSet: 990:5\n" + record,
                            "test.prof:2") &&
                        rejects("!CrossWorkingSet: 1001:1\n" + record, "test.prof:1") &&
                        rejects(record + "!CrossWorkingSet: 990:5\n", "test.prof:6"),
                    "a probe working-set summary precedes records and names each percentile once") && ok;
    }

    // Flow inference. A diamond whose arms ran 30 and 70 times: the join
    // and the entry follow from the arms.
    {
        const auto counts = infer({{Id{1}, Id{2}}, {Id{3}}, {Id{3}}, {}},
                                  {std::nullopt, 30, 70, std::nullopt});
        ok = expect(counts == std::vector<std::uint64_t>{100, 30, 70, 100},
                    "the counts of a diamond's entry and join") && ok;
    }
    // A loop whose header ran 100 times from an entry that ran 10: the latch
    // and the exit follow.
    {
        const auto counts = infer({{Id{1}}, {Id{2}, Id{3}}, {Id{1}}, {}},
                                  {10, 100, std::nullopt, std::nullopt});
        ok = expect(counts == std::vector<std::uint64_t>{10, 100, 90, 10},
                    "the counts of a loop's latch and exit") && ok;
    }
    // Two unknown arms share what their known entry leaves evenly.
    {
        const auto counts = infer({{Id{1}, Id{2}}, {Id{3}}, {Id{3}}, {}},
                                  {9, std::nullopt, std::nullopt, std::nullopt});
        ok = expect(counts == std::vector<std::uint64_t>{9, 5, 4, 9},
                    "unknown arms sharing their entry's count") && ok;
    }
    // A block nothing reaches counts zero.
    {
        const auto counts = infer({{}, {}}, {4, std::nullopt});
        ok = expect(counts == std::vector<std::uint64_t>{4, 0}, "an unreachable block") && ok;
    }
    {
        // The sampled right arm leaves no flow for the uncaptured error
        // arm. The gap between observations carries the right arm's count.
        const std::vector<std::vector<std::uint32_t>> cfg{{1, 4}, {2}, {3}, {}, {}};
        const std::vector<sample::BlockCount> samples{
            {200, true}, {200, true}, {}, {200, true}, {0, true}};
        ok = expect(sample::conserve_block_counts(0, cfg, samples) ==
                        std::vector<std::uint64_t>{200, 200, 200, 200, 0},
                    "a hole between samples fills without warming an error arm") && ok;
    }
    {
        // The call count closes a loop through an unmeasured latch.
        const std::vector<std::vector<std::uint32_t>> cfg{{1}, {2, 4}, {3}, {1}, {}};
        const std::vector<sample::BlockCount> samples{
            {40, true}, {0, true}, {120, true}, {}, {40, true}};
        ok = expect(sample::conserve_block_counts(0, cfg, samples) ==
                        std::vector<std::uint64_t>{40, 160, 120, 120, 40},
                    "a counted call supplies its latch and overrides a zero header") && ok;
    }
    {
        const std::vector<std::vector<std::uint32_t>> cfg{{1}, {2, 4}, {3}, {1}, {}};
        const std::vector<sample::BlockCount> samples{
            {0, true}, {0, true}, {120, true}, {}, {0, true}};
        ok = expect(sample::conserve_block_counts(0, cfg, samples) ==
                        std::vector<std::uint64_t>{0, 120, 120, 120, 0},
                    "loop iterations survive a zero function head") && ok;
    }
    {
        const std::vector<std::vector<std::uint32_t>> cfg{{1}, {2}, {}, {3}};
        const std::vector<sample::BlockCount> samples{
            {UINT64_MAX, true}, {0, true}, {}, {30, true}};
        ok = expect(sample::conserve_block_counts(0, cfg, samples) ==
                        std::vector<std::uint64_t>{UINT64_MAX, UINT64_MAX, UINT64_MAX, 0},
                    "flow handles full-width samples and excludes unreachable cycles") && ok;
    }
    {
        // Since the capture the function lost a block and a call after the
        // first block, and the code of a later block changed.
        const auto parsed = parse("f:400:10\n 1.11: 10\n 2.22: 0\n 3: 10 log:10\n 4.44: 90\n 5: 90 g:90\n"
                                  " 6.66: 30\n 7.77: 60\n 8: h:55\n  1.101: 55\n  2.102: 5\n"
                                  "  !CrossFunctionId: h\n  !CFGChecksum: 5\n"
                                  " !CrossProbeVersion: 1\n !CrossFunctionId: f\n !CFGChecksum: 3\n");
        const auto call = [](std::string_view callee) {
            return sample::ProbeShape::Probe{sample::call_fingerprint(callee), true};
        };
        const sample::ProbeShape f{{"f", "f", 4, true}, {{11}, {44}, call("g"), {67}, {77}, call("h")}};
        sample::ProbeShape h{{"h", "h", 5, true}, {{101}, {102}}};
        const sample::ProbeShapes shapes{{"f", &f}, {"h", &h}};
        const auto* stale = parsed.profile ? parsed.profile->stale_probe(f.function) : nullptr;
        const auto now = stale ? sample::match_probes(*stale, f, shapes) : std::nullopt;
        ok = expect(now && now->checksum == 4 && now->lines == std::map<sample::Key, std::uint64_t>{
                        {{1, 0}, 10}, {{2, 0}, 90}, {{3, 0}, 90}, {{4, 0}, 30}, {{5, 0}, 60}} &&
                        now->calls.size() == 1 && now->calls.at({3, 0}).at("g") == 90 && now->inlined.size() == 1 &&
                        now->inlined[0].site == sample::Key{6, 0} && now->inlined[0].count({2, 0}) == 5,
                    "the probes of a changed function keep their counts") && ok;
        // The inlined function changed too: a new block runs first.
        h = {{"h", "h", 6, true}, {{100}, {101}, {102}}};
        const auto both = stale ? sample::match_probes(*stale, f, shapes) : std::nullopt;
        ok = expect(both && both->inlined.size() == 1 && both->inlined[0].checksum == 6 &&
                        !both->inlined[0].count({1, 0}) && both->inlined[0].count({2, 0}) == 55,
                    "the probes of a changed inlined function keep their counts") && ok;
        const sample::ProbeShape other{{"f", "f", 9, true}, {{1}, {2}, {44}}};
        ok = expect(stale && !sample::match_probes(*stale, other, shapes),
                    "a function that kept less than half of its counts stays stale") && ok;
    }
    return ok ? 0 : 1;
}
