// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/input.hpp"
#include "common/compression.hpp"
#include "common/sample_profile.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <ostream>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>

namespace cross::linker {

bool dump_sample_probes(const std::filesystem::path& path, std::ostream& out,
                        Diagnostics& diagnostics) {
    std::vector<ProbeSite> sites;
    if (!read_probe_image(path, sites, diagnostics)) return false;
    using Probe = std::tuple<std::string, std::string, std::uint64_t, std::string,
                             sample::ProbeKind, std::uint32_t, std::string>;
    struct Place { std::uint32_t flags{}, size{}, fingerprint{}; };
    std::map<Probe, std::map<std::uint64_t, Place>> groups;
    for (auto& [pc, entry] : sites) {
        std::ostringstream inline_path;
        for (const auto& frame : entry.path) {
            if (inline_path.tellp() != 0) inline_path << ';';
            inline_path << frame.call << ',' << frame.function.name << ','
                        << frame.function.identity << ',' << frame.function.checksum;
        }
        auto& place = groups[{std::move(entry.root.name), std::move(entry.root.identity),
            entry.root.checksum, inline_path.str(), entry.kind, entry.probe, std::move(entry.target)}][pc];
        place = {place.flags | entry.flags, entry.size, entry.fingerprint};
    }
    out << "# cross sample probes v2\n"
           "root\tidentity\tchecksum\tpath\tkind\tprobe\tpc\tsize\tcopy\tmark\ttarget\tfingerprint\n";
    constexpr std::array kinds{"root", "cold", "block", "call", "inline-call"};
    for (const auto& [probe, copies] : groups) {
        const auto& [name, identity, checksum, inline_path, kind, id, target] = probe;
        unsigned copy = 0;
        for (const auto& [pc, place] : copies) {
            out << name << '\t' << identity << '\t' << checksum << '\t' << inline_path << '\t'
                << kinds[static_cast<unsigned>(kind)] << '\t' << id << "\t0x" << std::hex
                << pc << std::dec << '\t' << place.size << '\t' << ++copy << '\t'
                << (place.flags & sample::probe_anchor_slot ? "slot" : "anchor") << '\t' << target << '\t';
            if (place.fingerprint) out << place.fingerprint;
            out << '\n';
        }
    }
    return static_cast<bool>(out);
}

namespace {

// How often the instructions of an image ran, by address, with the sums of
// all counts before each, and where its calls went.
class Counts {
public:
    using Targets = std::map<std::uint64_t, std::uint64_t>;
    bool read(const std::filesystem::path& path, std::uint64_t mask, Diagnostics& diagnostics);
    [[nodiscard]] std::uint64_t at(std::uint64_t address) const {
        const auto i = lower(address);
        return i < rows_.size() && rows_[i].first == address ? rows_[i].second : 0;
    }
    [[nodiscard]] std::uint64_t within(std::uint64_t address, std::uint64_t size) const {
        return sums_[lower(address + size)] - sums_[lower(address)];
    }
    [[nodiscard]] const Targets* targets(std::uint64_t call) const {
        const auto found = targets_.find(call);
        return found == targets_.end() ? nullptr : &found->second;
    }

private:
    [[nodiscard]] std::size_t lower(std::uint64_t address) const {
        return static_cast<std::size_t>(
            std::ranges::lower_bound(rows_, address, {}, &Row::first) - rows_.begin());
    }
    using Row = std::pair<std::uint64_t, std::uint64_t>;
    std::vector<Row> rows_;
    std::vector<std::uint64_t> sums_{0};
    std::unordered_map<std::uint64_t, Targets> targets_;
};

bool Counts::read(const std::filesystem::path& path, std::uint64_t mask, Diagnostics& diagnostics) {
    const auto text = read_input_file(path, "execution counts", diagnostics);
    if (!text) return false;
    std::map<std::uint64_t, std::uint64_t> counts;
    unsigned number = 0;
    for (std::string_view rest = *text; !rest.empty();) {
        const auto end = rest.find('\n');
        auto line = rest.substr(0, end);
        rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
        ++number;
        const auto skip = [&] { line.remove_prefix(std::min(line.find_first_not_of(" \t\r"), line.size())); };
        const auto value = [&](std::uint64_t& result, int base) {
            skip();
            if (base == 16 && line.starts_with("0x")) line.remove_prefix(2);
            const auto [stop, error] = std::from_chars(line.data(), line.data() + line.size(), result, base);
            line.remove_prefix(static_cast<std::size_t>(stop - line.data()));
            return error == std::errc{} && (line.empty() || line.find_first_of(" \t\r") == 0 || line.starts_with("->"));
        };
        skip();
        if (line.empty() || line.front() == '#') continue;
        std::uint64_t address{}, target{}, count{};
        bool valid = value(address, 16);
        const bool call = line.starts_with("->");
        if (call) {
            line.remove_prefix(2);
            valid = valid && value(target, 16);
        }
        if (!valid || !value(count, 10)) {
            diagnostics.command_error("execution counts '" + path.string() + "', line " + std::to_string(number) +
                                      ": expected an address and a count");
            return false;
        }
        if (call) targets_[address & mask][target & mask] += count;
        else counts[address & mask] += count;
    }
    rows_.assign(counts.begin(), counts.end());
    for (const auto& [address, count] : rows_) sums_.push_back(sums_.back() + count);
    return true;
}

// The counts of one function, or of a call that it inlined.
struct Body {
    using Call = std::tuple<std::uint32_t, std::string, std::string, std::uint64_t>;
    std::map<std::uint32_t, std::uint64_t> counts;
    std::map<std::uint32_t, std::uint32_t> fingerprints;
    std::map<std::uint32_t, std::map<std::string, std::uint64_t>> calls;
    std::map<Call, Body> inlined;

    void print(std::ostream& out, const std::string& indent) const;
};

void Body::print(std::ostream& out, const std::string& indent) const {
    for (const auto& [probe, count] : counts) {
        out << indent << probe;
        if (const auto found = fingerprints.find(probe); found != fingerprints.end()) out << '.' << found->second;
        out << ": " << count;
        if (const auto found = calls.find(probe); found != calls.end())
            for (const auto& [target, times] : found->second) out << ' ' << target << ':' << times;
        out << '\n';
    }
    for (const auto& [call, body] : inlined) {
        const auto& [probe, name, identity, checksum] = call;
        std::uint64_t total = 0;
        for (const auto& [id, count] : body.counts) total += count;
        out << indent << probe << ": " << name << ':' << total << '\n';
        body.print(out, indent + ' ');
        out << indent << " !CrossFunctionId: " << identity << '\n' << indent << " !CFGChecksum: " << checksum << '\n';
    }
}

// The hot or the cold part of a function, and the section that holds it.
struct Part {
    std::uint64_t address{};
    std::uint64_t size{};
    const InputSection* section{};
    bool cold{};
};

struct Function {
    std::vector<Part> parts;
    std::vector<const ProbeSite*> anchors;
    std::uint64_t total{};
    std::uint64_t head{};
    Body body;
};

} // namespace

bool print_sample_profile(const std::filesystem::path& path, std::span<const CaptureFile> captures,
                          std::ostream& out, Diagnostics& diagnostics) {
    std::vector<ProbeSite> sites;
    const auto file = read_probe_image(path, sites, diagnostics);
    if (!file) return false;
    const auto mask = file->object.elf64 ? ~std::uint64_t{0} : std::uint64_t{0xffffffff};

    std::vector<const InputSection*> code;
    for (const auto& section : file->sections)
        if (section && section->alloc() && section->size && (section->flags & elf::shf_execinstr)) code.push_back(section.get());
    // Sections whose addresses others have too are in memory only when a
    // capture says so.
    std::set<const InputSection*> shared;
    for (const auto* a : code)
        for (const auto* b : code)
            if (a != b && a->input_address < b->input_address + b->size && b->input_address < a->input_address + a->size) shared.insert(a);
    std::unordered_multimap<std::uint64_t, std::uint32_t> symbols;
    for (std::uint32_t i = 0; i < file->symbols.size(); ++i) {
        const auto& symbol = file->symbols[i];
        if (symbol.type == elf::stt_func && symbol.shndx < file->sections.size()) symbols.emplace(symbol.value & mask, i);
    }
    std::set<std::uint32_t> used;
    const auto section_of = [&](const ProbeSite& site) -> const InputSection* {
        const InputSection* found = nullptr;
        unsigned candidates = 0;
        for (const auto* section : code) {
            if (site.address - section->input_address >= section->size) continue;
            found = section;
            ++candidates;
        }
        if (candidates < 2) return found;
        const auto [first, last] = symbols.equal_range(site.address & mask);
        for (auto it = first; it != last; ++it) {
            const auto& symbol = file->symbols[it->second];
            const auto name = sample::escape_token(symbol.name);
            const auto& root = site.anchor.root.name;
            if (used.contains(it->second) || !name.starts_with(root) ||
                (site.anchor.kind == sample::ProbeKind::Root && name.size() != root.size())) continue;
            used.insert(it->second);
            return file->sections[symbol.shndx].get();
        }
        return nullptr;
    };

    std::map<std::tuple<std::string, std::string, std::uint64_t>, Function> functions;
    for (const auto& site : sites) {
        const auto& [kind, probe, root, inline_path, target, flags, size, fingerprint] = site.anchor;
        auto& function = functions[{root.name, root.identity, root.checksum}];
        if (kind == sample::ProbeKind::Block || kind == sample::ProbeKind::Call) function.anchors.push_back(&site);
        if (kind != sample::ProbeKind::Root && kind != sample::ProbeKind::Cold) continue;
        if (std::ranges::any_of(function.parts, [&](const Part& part) { return part.address == site.address; })) continue;
        function.parts.push_back({site.address, size, section_of(site), kind == sample::ProbeKind::Cold});
    }
    std::vector<Counts> counts(captures.size());
    for (std::size_t i = 0; i < captures.size(); ++i) {
        if (!counts[i].read(captures[i].path, mask, diagnostics)) return false;
        for (const auto& image : captures[i].images) {
            const CaptureFile one{{}, {image}};
            if (std::ranges::any_of(code, [&](const auto* section) { return one.names(section->name); })) continue;
            diagnostics.command_error("no code of an image '" + image + "' in '" + path.string() + "'");
            return false;
        }
    }
    const auto loaded = [&](const Part& part, const CaptureFile& capture) {
        return part.section && (!shared.contains(part.section) || capture.names(part.section->name));
    };

    // The functions that start at an address, by identity.
    std::unordered_multimap<std::uint64_t, std::pair<const Part*, const std::string*>> entries;
    for (const auto& [key, function] : functions)
        for (const auto& part : function.parts)
            if (!part.cold) entries.emplace(part.address & mask, std::pair{&part, &std::get<1>(key)});

    for (auto& [key, function] : functions) {
        for (std::size_t i = 0; i < captures.size(); ++i) {
            for (const auto& part : function.parts) {
                if (!loaded(part, captures[i])) continue;
                function.total += counts[i].within(part.address & mask, part.size);
                if (!part.cold) function.head += counts[i].at(part.address & mask);
            }
        }
        if (!function.total) continue;
        // A probe can have several copies, and a count of zero is known too.
        std::set<std::tuple<const Body*, std::uint32_t, std::uint64_t>> seen;
        for (const auto* site : function.anchors) {
            const auto part = std::ranges::find_if(function.parts, [&](const Part& range) {
                return site->address - range.address < range.size;
            });
            if (part == function.parts.end()) continue;
            auto* body = &function.body;
            for (const auto& [call, callee] : site->anchor.path)
                body = &body->inlined[{call, callee.name, callee.identity, callee.checksum}];
            if (!seen.insert({body, site->anchor.probe, site->address}).second) continue;
            std::uint64_t count = 0;
            for (std::size_t i = 0; i < captures.size(); ++i)
                if (loaded(*part, captures[i])) count += counts[i].at(site->address & mask);
            body->counts[site->anchor.probe] += count;
            if (site->anchor.kind == sample::ProbeKind::Block) body->fingerprints[site->anchor.probe] = site->anchor.fingerprint;
            else if (!site->anchor.target.empty()) body->calls[site->anchor.probe][site->anchor.target] += count;
            else for (std::size_t i = 0; i < captures.size(); ++i) {
                const auto* targets = loaded(*part, captures[i]) ? counts[i].targets(site->address & mask) : nullptr;
                if (!targets) continue;
                for (const auto& [address, times] : *targets) {
                    const auto [first, last] = entries.equal_range(address);
                    for (auto entry = first; entry != last; ++entry) {
                        if (!loaded(*entry->second.first, captures[i])) continue;
                        body->calls[site->anchor.probe][*entry->second.second] += times;
                        break;
                    }
                }
            }
        }
        const auto& [name, identity, checksum] = key;
        out << name << ':' << function.total << ':' << function.head << '\n';
        function.body.print(out, " ");
        out << " !CrossProbeVersion: " << sample::probe_version << "\n !CrossFunctionId: " << identity
            << "\n !CFGChecksum: " << checksum << '\n';
    }
    return static_cast<bool>(out);
}

} // namespace cross::linker
