// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/shared_endings.hpp"

#include "backend/native/debug_info.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/symbols.hpp"
#include "target/assembly_format.hpp"

#include <algorithm>
#include <iostream>
#include <map>
#include <set>

namespace cross::native {

void EndingRecorder::begin(const machine::Function& f, const hir::Function& e, const CompilerOptions& options,
                           unsigned alignment, unsigned reach, unsigned cost, const char* jump,
                           const char* delay, unsigned unit) {
    result_ = {};
    pending_.clear();
    if (!resolved_bool(options, "f.merge-function-tails") || own_section(e, options) ||
        options.section_group || options.code_model == CodeModel::Large || options.unwind_records ||
        options.profile_sample_capture || e.section || e.weak || e.naked || e.fixed_address ||
        !e.definition || e.definition->attribute("interrupt") || f.target_override ||
        !f.labels.empty() || !f.jump_tables.empty() || f.frame.dynamic_stack ||
        f.frame.regional() || !f.frame.components.empty() || f.frame.realign_outgoing_arguments ||
        (f.frame.prologue_block && *f.frame.prologue_block != f.entry) ||
        std::ranges::any_of(f.blocks, [](const auto& b) {
            return b.cold || std::ranges::any_of(b.instructions, [](const auto& i) { return i.patch.has_value(); });
        })) return;
    // Compare the complete fixed frame. A matching suffix ending at a
    // return then has the same remaining restores at each instruction.
    auto& key = result_.frame;
    key = {e.abi.value, f.frame.has_frame_pointer, f.frame.program ? f.frame.program->stack_size : f.frame.local_size};
    if (f.frame.program) {
        const auto& p = *f.frame.program;
        if (p.target_stack_effects || p.body_alignment > p.entry_alignment) return;
        key.insert(key.end(), {p.entry_alignment, p.entry_stack_residue, p.body_alignment});
        const auto unwind = [&](const auto& records) {
            key.push_back(static_cast<std::int64_t>(records.size()));
            for (const auto& r : records) {
                key.insert(key.end(), {static_cast<int>(r.kind), r.reg, r.offset, r.anchor_home.has_value()});
                if (r.anchor_home) key.insert(key.end(), {r.anchor_home->first, r.anchor_home->second});
            }
        };
        unwind(p.entry_unwind);
        for (const auto& op : p.prologue) {
            unwind(op.frame_unwind);
            key.push_back(op.frame_effect.has_value());
            if (!op.frame_effect) continue;
            const auto& effect = *op.frame_effect;
            key.insert(key.end(), {static_cast<int>(effect.operation), effect.stack_delta,
                                   static_cast<int>(effect.update), effect.base.id,
                                   effect.destination ? effect.destination->id : UINT32_MAX,
                                   static_cast<int>(effect.transfers.size())});
            for (const auto& s : effect.transfers)
                key.insert(key.end(), {s.reg.id, s.reg.mode.bits, s.offset});
        }
    }
    key.push_back(-1);
    for (const auto& s : f.stack_slots)
        if (s.saved_register && !s.elided)
            key.insert(key.end(), {s.saved_register->id, s.size, s.frame_offset.value_or(0)});
    result_.jump = jump;
    result_.delay = delay;
    result_.jump_bytes = cost;
    result_.reach = reach;
    result_.alignment = alignment;
    estimated_.clear();
    if (options.optimize_for != OptimizationGoal::Size && options.optimize_for != OptimizationGoal::MinimumSize &&
        std::ranges::any_of(f.blocks, [](const auto& b) { return b.prediction.has_value(); }))
        estimated_ = estimated_block_frequencies(f, 1024);
    cold_ = cold_function_ = f.blocks[f.entry.value].sampled_executions() == 0;
    whole_ = alignment <= unit && f.blocks.size() == 1 && !f.frame.local_size &&
        e.visibility == hir::SymbolVisibility::Default && !e.used &&
        (!f.frame.program || !f.frame.program->stack_size);
}

void EndingRecorder::block(const machine::Block& b) {
    barrier();
    if (!active()) return;
    const auto sample = b.sampled_executions();
    cold_ = sample ? !*sample : cold_function_ || (!estimated_.empty() && estimated_[b.id.value] <= 128);
}

void EndingRecorder::word(std::streamoff start, std::streamoff end, unsigned bytes, bool slot) {
    if (!active()) return;
    ++result_.instructions;
    if (!bytes || start < 0 || end <= start || end > UINT32_MAX) {
        barrier();
        return;
    }
    pending_.push_back({static_cast<unsigned>(start), static_cast<unsigned>(end), bytes, slot});
}

void EndingRecorder::finish() {
    if (pending_.empty()) return;
    const bool whole = whole_ && pending_.size() == result_.instructions;
    const bool preceded = pending_.size() < result_.instructions;
    result_.exits.push_back({std::move(pending_), cold_, whole, preceded});
    pending_.clear();
}

namespace {
struct Exit {
    mir::FunctionAssembly* body;
    const mir::CodeEnding* ending;
    std::uint64_t position;
};
struct Edit {
    unsigned start, length;
    std::string replacement;
    unsigned jump{};
    bool filled{};
};
using Edits = std::map<mir::FunctionAssembly*, std::vector<Edit>>;
std::string_view spelling(const Exit& exit, const mir::EndWord& word) {
    return std::string_view(exit.body->text).substr(word.begin, word.end - word.begin);
}
} // namespace

void share_endings(std::vector<mir::FunctionAssembly>& functions, const hir::Module& h,
                   const CompilerOptions& options, ObjectFormat format, DebugInfo& debug) {
    if (options.function_sections || !resolved_bool(options, "f.merge-function-tails") ||
        format == ObjectFormat::Unsupported ||
        (format == ObjectFormat::Coff && (options.unwind_tables || options.asynchronous_unwind_tables))) return;
    const bool size = options.optimize_for == OptimizationGoal::Size ||
                      options.optimize_for == OptimizationGoal::MinimumSize;
    std::vector<mir::FunctionAssembly*> order;
    for (auto& f : functions) order.push_back(&f);
    std::ranges::sort(order, [&](auto a, auto b) {
        const auto left = h.function(a->function).unit_index, right = h.function(b->function).unit_index;
        return left != right ? left < right : hir::emitted_before(h, a->function, b->function);
    });
    std::uint64_t position = 0;
    std::vector<Exit> exits;
    for (auto* f : order) {
        const auto& layout = f->endings;
        // Unknown expansions, including raw assembly, start another window.
        if (!layout.jump) { position += 1ULL << 32; continue; }
        // Upper bound including alignment and local branch relaxation.
        const auto span = layout.alignment + 64ULL +
            (16ULL + options.loop_alignment) * layout.instructions;
        for (const auto& end : layout.exits)
            if (span * 2 < layout.reach) exits.push_back({f, &end, position});
        position += span;
    }
    std::stable_sort(exits.begin(), exits.end(), [](const auto& a, const auto& b) {
        if (a.ending->words.size() != b.ending->words.size())
            return a.ending->words.size() > b.ending->words.size();
        // A label or paired relocation may immediately precede the
        // shareable suffix. Prefer it to a standalone copy of that suffix.
        return a.ending->preceded && !b.ending->preceded;
    });

    // Intern the already serialized words, relocation expressions included.
    // No assembly is parsed. Only retained exits can be jump destinations.
    using Link = std::pair<unsigned, std::string_view>;
    std::map<Link, unsigned> suffix;
    std::map<std::vector<std::int64_t>, unsigned> frames;
    std::map<std::pair<unsigned, unsigned>, const Exit*> hosts;
    std::set<std::pair<const Exit*, std::size_t>> occupied;
    Edits edits;
    unsigned next_label = 0;
    for (const auto& exit : exits) {
        const auto& plan = exit.body->endings;
        const auto& words = exit.ending->words;
        const auto& e = h.function(exit.body->function);
        const auto frame = frames.try_emplace(plan.frame, frames.size()).first->second;
        const Exit* best = nullptr;
        std::size_t index = 0, start = 0;
        unsigned bytes = 0, id = 0;
        bool interior = false;
        std::vector<unsigned> path;
        for (std::size_t i = words.size(); i-- > 0;) {
            const auto& word = words[i];
            id = suffix.try_emplace(Link{id, spelling(exit, word)}, suffix.size() + 1).first->second;
            path.push_back(id);
            bytes += word.bytes;
            const auto found = hosts.find({frame, id});
            if (found == hosts.end()) continue;
            const auto* host = found->second;
            if (host->body == exit.body || (!size && !exit.ending->cold) ||
                std::string_view(host->body->endings.jump) != plan.jump) continue;
            const auto target = static_cast<unsigned>(host->ending->words.size() - path.size());
            const auto distance = std::max(exit.position, host->position) - std::min(exit.position, host->position);
            // Removing the definition also removes the pool printed after
            // it. Other functions in this unit may use its literals even
            // when their owner can enter the middle of this host.
            const bool entry = format == ObjectFormat::Elf && i == 0 && exit.ending->whole &&
                !exit.body->unit_literals && (target || host->ending->preceded) &&
                !occupied.contains({host, target});
            if (!entry && (distance >= plan.reach / 2 ||
                           bytes + (plan.delay && i && words[i - 1].slot ? 4 : 0) <= plan.jump_bytes)) continue;
            best = host;
            index = target;
            start = i;
            interior = entry;
        }
        if (!best) {
            for (const auto node : path) hosts[{frame, node}] = &exit;
            continue;
        }
        if (options.verbose)
            std::cerr << "cc: shared " << (interior ? "entry " : "exit ") << e.link_symbol << " with "
                      << h.function(best->body->function).link_symbol << " at word " << index << '\n';
        const auto& kept = best->ending->words;
        auto& labels = edits[best->body];
        if (interior) {
            const auto symbol = assembly_symbol(format, e.link_symbol);
            occupied.insert({best, index});
            const auto end = ".Lcross.tail.end." + hir::label_stem(e);
            auto entry = e.linkage == Linkage::Global ? ".globl " + symbol + "\n" : std::string{};
            entry += ".type " + symbol + ",@function\n" + symbol + ":\n";
            labels.push_back({kept[index].begin, 0, std::move(entry)});
            labels.push_back({kept.back().end, 0, end + ":\n.size " + symbol + ", " + end + "-" + symbol + "\n"});
            debug.shared_entry(e.id);
            edits[exit.body].push_back({0, static_cast<unsigned>(exit.body->text.size()), {}});
            continue;
        }
        const auto label = assembly_local_prefix(format) + "cross.tail." + hir::label_stem(e) + "." +
                           std::to_string(next_label++);
        labels.push_back({kept[index].begin, 0, label + ":\n"});
        std::string jump = plan.jump + label + "\n";
        const bool filled = plan.delay && start && words[start - 1].slot;
        const auto transfer = static_cast<unsigned>(jump.size());
        if (plan.delay) {
            if (filled) jump += spelling(exit, words[--start]);
            else jump += plan.delay;
        }
        for (std::size_t i = start; i < words.size(); ++i) {
            const auto& word = words[i];
            edits[exit.body].push_back({word.begin, word.end - word.begin, std::move(jump),
                                        i == start ? transfer : 0U, filled});
            jump.clear();
        }
    }
    for (auto& [body, changes] : edits) {
        std::stable_sort(changes.begin(), changes.end(), [](auto& a, auto& b) { return a.start > b.start; });
        for (const auto& change : changes) {
            if (body->listing)
                body->listing->edit(change.start, change.length, static_cast<unsigned>(change.replacement.size()),
                                    change.jump, change.filled);
            body->text.replace(change.start, change.length, change.replacement);
        }
    }
}

} // namespace cross::native
