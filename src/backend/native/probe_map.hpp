// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/probe_map.hpp"
#include "common/sample_profile.hpp"
#include "middle/mir.hpp"

#include <algorithm>
#include <ostream>
#include <span>

namespace cross::native {

// Local labels keep absolute relocations in the non-allocated map without
// adding a public symbol or a reference from executable code.
class ProbeMap {
public:
    ProbeMap(const mir::ManagedModule& module, const mir::ManagedFunction& function,
             std::string prefix, unsigned width, bool capture)
        : functions_(module.probe_functions), fingerprints_(module.probe_fingerprints),
          sites_(function.inline_sites), source_(function.source),
          root_(functions_[function.source.value]), prefix_(std::move(prefix)),
          width_(width), capture_(capture),
          identify_(module.sample_profile && !module.sample_profile->probes.empty()) {
        if (identify_ && module.sample_profile->find_probe(root_))
            signature_ = std::to_string(module.sample_profile->probe_signature);
    }

    void part(std::ostream& code, bool cold) {
        const auto label = next_label();
        code << label << ":\n";
        anchors_.push_back({label, cold ? sample::ProbeKind::Cold : sample::ProbeKind::Root});
        part_ = anchors_.size() - 1;
    }

    void end_part(std::ostream& code) {
        auto& anchor = anchors_[part_];
        anchor.end = anchor.label + ".end";
        code << anchor.end << ":\n";
    }

    void block(std::ostream& code, std::span<const mir::ProbeOrigin> origins, bool slot = false) {
        if (!capture_ || origins.empty()) return;
        const auto label = next_label();
        const auto before = anchors_.size();
        for (const auto& origin : origins) {
            auto path = inline_path(origin.site);
            if (!path) continue;
            anchors_.push_back({label, origin.kind, origin.id, slot ? sample::probe_anchor_slot : 0,
                                std::move(*path), {}, {}, fingerprint(origin.site, origin.id)});
        }
        if (anchors_.size() != before) code << label << ":\n";
    }

    void call(std::ostream& code, std::uint32_t id, std::optional<mir::InlineSiteId> site,
              std::optional<hir::FunctionId> callee) {
        if (!capture_ || !id) return;
        auto path = inline_path(site);
        if (!path) return;
        const auto label = next_label();
        code << label << ":\n";
        const auto target = callee && callee->value < functions_.size()
            ? functions_[callee->value].identity : std::string{};
        anchors_.push_back({label, sample::ProbeKind::Call, id, 0, std::move(*path), target, {},
                            fingerprint(site, id)});
    }

    void emit(std::ostream& out) const {
        if (anchors_.empty()) return;
        if (capture_) emit_records(out, false);
        if (identify_) emit_records(out, true);
    }

private:
    void emit_records(std::ostream& out, bool identity_only) const {
        out << ".pushsection " << (identity_only ? sample::probe_identity_section
                                                 : sample::probe_map_section)
            << (identity_only ? ",\"e\",@progbits\n" : ",\"\",@progbits\n")
            << ".balign 8\n";
        for (std::size_t index = 0; index < anchors_.size(); ++index) {
            const auto& anchor = anchors_[index];
            if (identity_only && anchor.kind != sample::ProbeKind::Root &&
                anchor.kind != sample::ProbeKind::Cold) continue;
            const auto start = prefix_ + (identity_only ? ".identity." : ".record.") + std::to_string(index);
            const auto end = start + ".end";
            out << start << ":\n.4byte " << sample::probe_map_version << ',' << end << '-' << start
                << ',' << static_cast<unsigned>(anchor.kind) << ',' << anchor.id << ','
                << anchor.flags << ',' << anchor.path.size() << "\n." << width_ << "byte "
                << anchor.label << "\n.8byte " << root_.checksum << "\n.4byte ";
            if (anchor.end.empty()) out << '0';
            else out << anchor.end << '-' << anchor.label;
            out << ',' << anchor.fingerprint << '\n';
            string(out, root_.name);
            string(out, root_.identity);
            string(out, identity_only ? signature_ : anchor.target);
            for (const auto& frame : anchor.path) {
                out << ".4byte " << frame.call << "\n.8byte " << frame.function.checksum << '\n';
                string(out, frame.function.name);
                string(out, frame.function.identity);
            }
            out << ".balign 8\n" << end << ":\n";
        }
        out << ".popsection\n";
    }

    struct Anchor {
        std::string label;
        sample::ProbeKind kind;
        std::uint32_t id{};
        std::uint32_t flags{};
        std::vector<sample::ProbeFrame> path{};
        std::string target{};
        std::string end{};
        std::uint32_t fingerprint{};
    };

    static void string(std::ostream& out, std::string_view value) {
        // Function and target tokens contain only wire-format characters.
        out << ".asciz \"" << value << "\"\n";
    }

    std::string next_label() const { return prefix_ + '.' + std::to_string(anchors_.size()); }

    std::uint32_t fingerprint(std::optional<mir::InlineSiteId> site, std::uint32_t id) const {
        return fingerprints_[(site ? sites_[site->value].callee : source_).value][id - 1];
    }

    std::optional<std::vector<sample::ProbeFrame>> inline_path(
        std::optional<mir::InlineSiteId> site) const {
        std::vector<sample::ProbeFrame> path;
        for (; site; site = sites_[site->value].parent) {
            const auto& frame = sites_[site->value];
            if (!frame.call_probe || frame.callee.value >= functions_.size() ||
                !functions_[frame.callee.value].defined) return std::nullopt;
            path.push_back({frame.call_probe, functions_[frame.callee.value]});
        }
        std::ranges::reverse(path);
        return path;
    }

    std::span<const sample::ProbeFunction> functions_;
    std::span<const std::vector<std::uint32_t>> fingerprints_;
    std::span<const mir::InlineSite> sites_;
    hir::FunctionId source_;
    const sample::ProbeFunction& root_;
    std::string prefix_;
    unsigned width_;
    bool capture_;
    bool identify_;
    std::string signature_;
    std::vector<Anchor> anchors_;
    std::size_t part_{};
};

} // namespace cross::native
