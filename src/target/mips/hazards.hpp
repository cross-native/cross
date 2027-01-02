// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"
#include "model/model.hpp"
#include "target/mips/features.hpp"
#include "target/mips/instructions.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <bitset>
#include <deque>
#include <ios>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

namespace cross::mips {

// Final target-local Machine IR. The spelling payload belongs to the
// serializer. The word count and effects also describe late expansions.
enum class WordFlow : std::uint8_t {
    Next, Conditional, Annulled, Jump, Call, CompactConditional, CompactJump, CompactCall, Exit,
};

inline WordFlow word_flow(const ModelInstruction& form) {
    if (form.control == InstructionControlEffect::None) return WordFlow::Next;
    const bool link = form.mnemonic == "jalr" ||
        std::ranges::any_of(form.writes, [](const ModelEffect& effect) {
            return effect.kind == ModelEffect::Kind::Register && effect.name == "ra";
        });
    if (link) return form.delay_slot ? WordFlow::Call : WordFlow::CompactCall;
    if (form.control == InstructionControlEffect::ConditionalBranch) {
        if (!form.delay_slot) return WordFlow::CompactConditional;
        return form.likely ? WordFlow::Annulled : WordFlow::Conditional;
    }
    if (form.delay_slot) return WordFlow::Jump;
    return form.control == InstructionControlEffect::UnconditionalBranch ? WordFlow::CompactJump : WordFlow::Exit;
}

struct HazardAccess {
    std::string resource;
    unsigned stage{};
    bool writes{};
};

// The high doubleword of an EE GPR is live only for a quadword
// operand. Scalar writes leave it untouched.
inline constexpr unsigned hi1_storage = 67, lo1_storage = 68, sa_storage = 69;
inline constexpr unsigned high_gpr = 70;
inline constexpr unsigned rsp_storage = high_gpr + 32;
using IssuedUnits = std::bitset<rsp_storage + rsp_resources.size()>;

struct WordEffects {
    std::bitset<5> events;
    IssuedUnits reads, writes;
    std::optional<machine::PhysicalRegisterId> delayed_result;
    std::optional<machine::PhysicalRegisterId> forwarded_merge_input;
    std::vector<HazardAccess> resources;
    bool may_load{}, may_store{}, ordinary_load{};
    bool transfer_delay{};
    bool forwardable_merge{};
    bool reads_fcc{};
    bool writes_fcc{};
    bool writes_fcsr{};
    bool reads_hilo{};
    bool writes_hilo{};
    bool fp_multiply{};
    // A copied slot reaches a resume label whose original instruction
    // already supplies the delay on entry. The other edge has no user.
    bool result_at_resume{};

    bool in(HazardEvent event) const {
        return events.test(static_cast<unsigned>(event));
    }
};

enum class HazardGap {
    None, Load, Transfer, Fcc, Fcsr, Hilo, Multiply, ClassWrite, Execution, ForbiddenSlot,
};

inline std::string_view gap_name(HazardGap gap) {
    switch (gap) {
    case HazardGap::Load: return "load delay";
    case HazardGap::Transfer: return "coprocessor transfer";
    case HazardGap::Fcc: return "floating condition";
    case HazardGap::Fcsr: return "floating control";
    case HazardGap::Hilo: return "HI/LO read to write";
    case HazardGap::Multiply: return "VR4300 multiply pair";
    case HazardGap::ClassWrite: return "model class write";
    case HazardGap::Execution: return "model execution hazard";
    case HazardGap::ForbiddenSlot: return "forbidden slot";
    case HazardGap::None: return {};
    }
    return {};
}

struct IssuedInstruction {
    InstructionCostId opcode;
    std::string_view mnemonic;
    // The model supplies each field's type. Offsets keep symbol spelling
    // and relocation expressions intact when the stream moves in memory.
    const ModelInstruction* form{};
    std::string operands;
    std::vector<std::size_t> field_ends;
    std::vector<std::string> targets;
    std::string jalr_hint;
    std::optional<std::uint32_t> encoding;
    WordEffects effects;
    std::optional<hir::FunctionId> direct_callee;
    std::streamoff directive_offset{};
    std::size_t debug_mark{};
    machine::BlockId block;
    unsigned width{1};
    WordFlow flow{WordFlow::Next};
    // In a delay slot, a copy of the word in front of the branch's target.
    bool of_target{};
    HazardGap padding{HazardGap::None};

    bool nop() const { return opcode == InstructionCostId{Instruction::Nop}; }

    std::string_view field(std::size_t i) const {
        const auto first = i ? field_ends[i - 1] + 1 : 0;
        return std::string_view(operands).substr(first, field_ends[i] - first);
    }
};

struct PlannedLabel {
    std::string name;
    bool external_entry{};
    std::streamoff directive_offset{};
    std::size_t debug_mark{};
};

struct LayoutDirective {
    unsigned alignment{1};
    unsigned bytes{};
    bool new_part{};
};

using PlannedCode = std::variant<IssuedInstruction, PlannedLabel, LayoutDirective>;

// An R5900 back edge ending a loop of at most six words, with no earlier
// transfer in the loop, requires a NOP slot. Labels denote positions before
// any following padding, so a resumed edge uses the same distance as the
// assembler.
inline std::unordered_set<std::uint32_t> filled_short_loops(
    std::span<const PlannedCode> code) {
    std::unordered_set<std::uint32_t> filled;
    std::unordered_map<std::string_view, std::size_t> labels;
    std::size_t position = 0;
    std::optional<std::size_t> last_transfer;
    std::optional<machine::BlockId> short_back_edge;
    for (const auto& record : code) {
        if (const auto* label = std::get_if<PlannedLabel>(&record)) {
            labels[label->name] = position;
            continue;
        }
        if (std::holds_alternative<LayoutDirective>(record)) continue;
        const auto& word = std::get<IssuedInstruction>(record);
        if (short_back_edge && !word.nop()) filled.insert(short_back_edge->value);
        short_back_edge.reset();
        if (!word.targets.empty() && (word.flow == WordFlow::Conditional || word.flow == WordFlow::Annulled)) {
            const auto target = labels.find(word.targets.front());
            if (target != labels.end() &&
                (!last_transfer || *last_transfer < target->second) &&
                position - target->second + word.width + 1 <= 6) {
                short_back_edge = word.block;
            }
        }
        if (word.flow != WordFlow::Next) last_transfer = position;
        position += word.width;
    }
    return filled;
}

// Minimum separation from an outstanding class write at each boundary.
// Missing summaries give no credit. A complete path needs no padding.
struct HazardBoundaries {
    using Credits = std::unordered_map<std::uint32_t, unsigned>;
    Credits entries, continuations;

    static void meet(Credits& credits, hir::FunctionId id, unsigned count) {
        auto [it, fresh] = credits.try_emplace(id.value, count);
        if (!fresh) it->second = std::min(it->second, count);
    }

    static unsigned credit(const Credits& credits, hir::FunctionId id) {
        const auto found = credits.find(id.value);
        return found == credits.end() ? 0 : found->second;
    }
};

class HazardPass {
public:
    explicit HazardPass(const TargetInfo& target, bool execution_barrier,
                        const HazardStages* stages = nullptr)
        : target_(target), execution_barrier_(execution_barrier), stages_(stages) {}

    unsigned stage_of(const HazardFact& fact) const {
        if (stages_ && !fact.stage_name.empty()) {
            const auto found = stages_->find(fact.stage_name);
            if (found != stages_->end()) return found->second;
        }
        return fact.stage;
    }

    void begin(std::span<const InstructionEntry* const> forms) {
        forms_ = forms;
        gap_limit_ = 2;
        for (const auto& event : target_.hazard_events)
            if (event.writes) gap_limit_ = std::max(gap_limit_, stage_of(event.fact));
        for (const auto* form : forms)
            for (const auto& write : form->hazard_writes) gap_limit_ = std::max(gap_limit_, stage_of(write));
        invalid_.clear();
        code_.clear();
        state_ = {};
        slot_.reset();
        previous_flow_ = WordFlow::Next;
    }

    // Advance the same issue state on the chosen words and on every gap.
    // A slot stays adjacent to its transfer. Charge a gap needed there to
    // the prefix before that transfer, retaining its directive boundary.
    std::span<PlannedCode> append(IssuedInstruction word) {
        unsigned gaps = 0;
        if (slot_) {
            for (auto gap = required(word); gap != HazardGap::None; gap = required(word)) {
                if (++gaps > gap_limit_) {
                    invalid_ = "unsatisfiable hazard in a delay slot";
                    break;
                }
                auto& transfer = std::get<IssuedInstruction>(code_[slot_->index]);
                auto padding = make_padding(gap, transfer);
                state_ = slot_->before;
                advance(padding);
                slot_->before = state_;
                advance(transfer);
                code_.insert(code_.begin() + static_cast<std::ptrdiff_t>(slot_->index++), std::move(padding));
                // A dependency produced by the transfer itself cannot be
                // separated from its slot. Let verification diagnose it.
                if (required(word) == gap && slot_->before.idle()) break;
            }
        }
        const auto first = code_.size();
        if (previous_flow_ == WordFlow::CompactConditional && word.flow != WordFlow::Next) {
            auto padding = make_padding(HazardGap::ForbiddenSlot, word);
            advance(padding);
            code_.emplace_back(std::move(padding));
        }
        if (!slot_) {
            for (auto gap = required(word); gap != HazardGap::None; gap = required(word)) {
                if (++gaps > gap_limit_) {
                    invalid_ = "hazard cannot be separated by padding";
                    break;
                }
                auto padding = make_padding(gap, word);
                advance(padding);
                code_.emplace_back(std::move(padding));
            }
        }
        slot_.reset();
        if (has_slot(word.flow)) slot_.emplace(Slot{code_.size(), state_});
        advance(word);
        previous_flow_ = word.flow;
        code_.emplace_back(std::move(word));
        return std::span(code_).subspan(first);
    }

    void layout_directive(LayoutDirective directive) { code_.emplace_back(directive); }

    void place_label(std::string name, bool external_entry = false, std::streamoff offset = 0,
                     std::size_t debug_mark = 0) {
        code_.emplace_back(PlannedLabel{std::move(name), external_entry, offset, debug_mark});
    }

    void direct_call(hir::FunctionId callee) {
        std::get<IssuedInstruction>(code_.back()).direct_callee = callee;
    }

    void boundaries(const HazardBoundaries* group, hir::FunctionId id) {
        boundaries_ = group;
        function_ = id;
    }

    void add_indirect_target(std::string target) {
        std::get<IssuedInstruction>(code_.back()).targets.push_back(std::move(target));
    }

    void finish_delayed_result(std::optional<machine::PhysicalRegisterId> result) {
        last_effects().delayed_result = result;
        record_delayed_result(last_effects());
    }

    void resume_delayed_result() {
        last_effects().result_at_resume = true;
        clear_delayed_result();
    }

    std::vector<PlannedCode> take_code() { return std::move(code_); }

    void rebuild(std::vector<PlannedCode> code) {
        begin(forms_);
        for (auto& item : code) {
            if (auto* word = std::get_if<IssuedInstruction>(&item)) {
                const bool resumed = word->effects.result_at_resume;
                append(std::move(*word));
                if (resumed) resume_delayed_result();
            } else {
                code_.push_back(std::move(item));
            }
        }
        pad_edges();
    }

    unsigned hilo_spacing() const { return state_.hilo; }
    std::span<PlannedCode> records() { return code_; }
    const std::vector<PlannedCode>& code() const { return code_; }

private:
    WordEffects& last_effects() {
        return std::get<IssuedInstruction>(code_.back()).effects;
    }

    struct Pending {
        std::string resource;
        unsigned stage{};
        unsigned separated{};
        unsigned required{};
        std::span<const HazardEvent> unseparated_by;
        bool class_write{};
        std::size_t producer{};
    };

    struct State {
        std::vector<Pending> pending;
        std::bitset<64> delayed, nonforwardable;
        unsigned hilo{};
        bool transfer{}, fcc{}, fcsr{}, multiply{};

        bool idle() const { return pending.empty() && delayed.none() && !hilo && !fcc && !fcsr && !multiply; }
    };
    struct Slot { std::size_t index; State before; };
    static bool has_slot(WordFlow flow) {
        return flow == WordFlow::Conditional || flow == WordFlow::Annulled ||
               flow == WordFlow::Call || flow == WordFlow::Jump;
    }

    static bool resource_family(std::string_view resource, const HazardFact& use) {
        if (!use.operand) return resource == use.resource;
        return resource.starts_with(use.resource) &&
            resource.size() > use.resource.size() && resource[use.resource.size()] == '.';
    }

    unsigned requirement(std::string_view resource, unsigned stage, bool class_write) const {
        unsigned result = 0;
        const auto consider = [&](const HazardFact& use) {
            if (!resource_family(resource, use)) return;
            const auto read = stage_of(use);
            if (stage > read + 1) result = std::max(result, stage - read - 1);
        };
        for (const auto& event : target_.hazard_events) {
            if (!event.writes) consider(event.fact);
        }
        if (class_write && !survey_) {
            for (const auto* form : forms_) {
                for (const auto& use : form->hazard_uses) consider(use);
            }
        } else {
            for (const auto& form : target_.instructions) {
                for (const auto& use : form.hazard_uses) consider(use);
            }
        }
        return result;
    }

    void write(std::string_view resource, unsigned stage, std::size_t producer,
               const HazardEventEntry* event = nullptr) {
        const auto required = requirement(resource, stage, event != nullptr);
        if (!required) return;
        std::erase_if(state_.pending, [&](const Pending& pending) {
            return pending.resource == resource;
        });
        const std::span<const HazardEvent> excluded = event
            ? std::span(event->unseparated_by) : std::span<const HazardEvent>{};
        state_.pending.push_back({std::string(resource), stage, 0, required,
                                  excluded, event != nullptr, producer});
    }

    // A caller or callee can issue a store in the transfer's slot.
    void seed_entry(unsigned credit = 0) {
        state_.pending.clear();
        for (const auto& event : target_.hazard_events) {
            if (event.writes) write(event.fact.resource, stage_of(event.fact), 0, &event);
        }
        for (auto& pending : state_.pending) pending.separated = credit;
        std::erase_if(state_.pending, [credit](const Pending& pending) {
            return credit >= pending.required;
        });
    }

    void separate(const WordEffects& effects) {
        for (auto& pending : state_.pending) {
            if (std::ranges::none_of(pending.unseparated_by, [&](HazardEvent event) {
                    return effects.in(event);
                })) {
                ++pending.separated;
            }
        }
        std::erase_if(state_.pending, [](const Pending& pending) {
            return pending.separated >= pending.required;
        });
    }

    IssuedInstruction make_padding(HazardGap why, const IssuedInstruction& before) const {
        IssuedInstruction padding;
        const bool barrier = why == HazardGap::Execution && execution_barrier_;
        padding.opcode = barrier ? Instruction::Ehb : Instruction::Nop;
        padding.mnemonic = barrier ? "ehb" : "nop";
        padding.padding = why;
        padding.directive_offset = before.directive_offset;
        padding.debug_mark = before.debug_mark;
        padding.block = before.block;
        padding.effects.events.set(static_cast<unsigned>(HazardEvent::Instruction));
        return padding;
    }

    HazardGap required(const IssuedInstruction& word) const {
        if (word.nop() || word.opcode == InstructionCostId{Instruction::Ehb}) return HazardGap::None;
        const auto& effects = word.effects;
        if (state_.delayed.any()) {
            for (unsigned unit = 0; unit < state_.delayed.size(); ++unit) {
                if (!state_.delayed.test(unit) || !effects.reads.test(unit)) continue;
                if (effects.forwarded_merge_input &&
                    effects.forwarded_merge_input->value == unit &&
                    !state_.nonforwardable.test(unit)) continue;
                return state_.transfer ? HazardGap::Transfer : HazardGap::Load;
            }
        }
        if (state_.fcc && effects.reads_fcc) return HazardGap::Fcc;
        if (state_.multiply && effects.fp_multiply) return HazardGap::Multiply;
        if (state_.hilo && effects.writes_hilo) return HazardGap::Hilo;
        if (state_.fcsr && effects.in(HazardEvent::Coprocessor)) return HazardGap::Fcsr;
        return HazardGap::None;
    }

    void clear_delayed_result() {
        state_.delayed.reset();
        state_.nonforwardable.reset();
    }

    void record_delayed_result(const WordEffects& effects) {
        clear_delayed_result();
        if (effects.delayed_result) {
            const auto unit = effects.delayed_result->value;
            state_.delayed.set(unit);
            state_.nonforwardable.set(unit, !effects.forwardable_merge);
        }
    }

    void advance(const IssuedInstruction& word) {
        const auto& effects = word.effects;
        record_delayed_result(effects);
        state_.transfer = effects.transfer_delay;
        state_.fcc = effects.writes_fcc;
        state_.fcsr = effects.writes_fcsr;
        state_.multiply = effects.fp_multiply;
        if (effects.reads_hilo) state_.hilo = 2;
        else if (state_.hilo) --state_.hilo;
    }

    // At a join, each outstanding producer on either incoming edge can
    // constrain the next consumer. Keep its shortest paid separation.
    static bool merge(State& into, const State& from) {
        bool changed = false;
        const auto join = [&](auto& a, const auto& b) {
            const auto old = a;
            a |= b;
            changed |= old != a;
        };
        join(into.delayed, from.delayed);
        join(into.nonforwardable, from.nonforwardable);
        join(into.transfer, from.transfer);
        join(into.fcc, from.fcc);
        join(into.fcsr, from.fcsr);
        join(into.multiply, from.multiply);
        if (from.hilo > into.hilo) {
            into.hilo = from.hilo;
            changed = true;
        }
        for (const auto& writer : from.pending) {
            const auto same = std::ranges::find_if(into.pending, [&](const Pending& p) {
                return p.resource == writer.resource && p.stage == writer.stage &&
                       p.class_write == writer.class_write && p.unseparated_by.data() == writer.unseparated_by.data();
            });
            if (same == into.pending.end()) {
                into.pending.push_back(writer);
                changed = true;
            } else if (writer.separated < same->separated) {
                *same = writer;
                changed = true;
            }
        }
        return changed;
    }

    struct EdgeGap {
        std::size_t position;
        HazardGap reason;

        // Execution hazards belong to the writer, even if the user is
        // beyond a join. Class writes constrain only an actual reader.
        bool after() const { return reason == HazardGap::Execution; }
    };

    // Only the CFG replay knows which resource writes reach a word.
    // Charge a slot's consumer gap to its transfer to keep them adjacent.
    std::optional<EdgeGap> issue(const IssuedInstruction& word, std::size_t position,
                                 std::size_t bundle, bool leaving = false) {
        const auto& effects = word.effects;
        if (!word.nop() && word.opcode != InstructionCostId{Instruction::Ehb}) {
            for (const auto& pending : state_.pending) {
                const auto conflict = [&](std::string_view resource, unsigned stage) {
                    return pending.resource == resource && pending.stage > stage + 1 + pending.separated;
                };
                const auto implicit = [&](const HazardEventEntry& event) {
                    // An outgoing jump counts toward interrupt visibility
                    // at the destination. Check its slot independently.
                    if (leaving && event.event == HazardEvent::Instruction) return false;
                    return !event.writes && effects.in(event.event) &&
                        conflict(event.fact.resource, stage_of(event.fact));
                };
                const auto reads = [&](const HazardAccess& access) {
                    return !access.writes && conflict(access.resource, access.stage);
                };
                if (std::ranges::any_of(target_.hazard_events, implicit) ||
                    std::ranges::any_of(effects.resources, reads)) {
                    if (pending.class_write) return EdgeGap{bundle, HazardGap::ClassWrite};
                    return EdgeGap{pending.producer, HazardGap::Execution};
                }
            }
        }
        const auto gap = required(word);
        if (gap != HazardGap::None) return EdgeGap{bundle, gap};
        advance(word);
        separate(effects);
        if (word.opcode == InstructionCostId{Instruction::Ehb})
            std::erase_if(state_.pending, [](const Pending& p) { return !p.class_write; });
        for (const auto& event : target_.hazard_events) {
            if (event.writes && effects.in(event.event))
                write(event.fact.resource, stage_of(event.fact), position, &event);
        }
        for (const auto& access : effects.resources) {
            if (access.writes) write(access.resource, access.stage, position);
        }
        return {};
    }

    // After the transfer and any executed slot, an unknown successor
    // can be the earliest reader of any remaining execution resource.
    std::optional<EdgeGap> exit_gap() const {
        for (const auto& pending : state_.pending) {
            if (!pending.class_write) return EdgeGap{pending.producer, HazardGap::Execution};
        }
        return {};
    }

    // Replay the issued bundles, including taken-only slots and call
    // continuations. Labels refer to positions before their padding.
    std::optional<EdgeGap> edge_gap(HazardBoundaries* survey = nullptr) const {
        std::vector<std::size_t> positions;
        std::unordered_map<std::string_view, std::size_t> labels;
        std::unordered_set<std::size_t> entries;
        std::vector<std::size_t> external_entries;
        for (std::size_t i = 0; i < code_.size(); ++i) {
            if (const auto* label = std::get_if<PlannedLabel>(&code_[i])) {
                labels.emplace(label->name, positions.size());
                entries.insert(positions.size());
                if (label->external_entry) external_entries.push_back(positions.size());
            } else if (std::holds_alternative<IssuedInstruction>(code_[i])) positions.push_back(i);
        }
        std::unordered_map<std::size_t, State> states;
        std::deque<std::size_t> queue;
        const auto enqueue = [&](std::size_t position, const State& state) {
            if (position >= positions.size()) return;
            auto [i, fresh] = states.try_emplace(position, state);
            if (fresh || merge(i->second, state)) queue.push_back(position);
        };
        HazardPass audit(target_, execution_barrier_, stages_);
        audit.begin(forms_);
        audit.survey_ = survey != nullptr;
        audit.seed_entry(boundaries_ ? HazardBoundaries::credit(boundaries_->entries, function_) : 0);
        enqueue(0, audit.state_);
        audit.seed_entry();
        for (auto entry : external_entries) enqueue(entry, audit.state_);
        const auto continuation = [&](const IssuedInstruction& word) {
            audit.seed_entry(boundaries_ && word.direct_callee
                ? HazardBoundaries::credit(boundaries_->continuations, *word.direct_callee) : 0);
        };
        const auto outgoing = [&](const IssuedInstruction& word) {
            if (!survey) return;
            unsigned credit = std::numeric_limits<unsigned>::max();
            for (const auto& pending : audit.state_.pending)
                if (pending.class_write) credit = std::min(credit, pending.separated);
            if (word.direct_callee)
                HazardBoundaries::meet(survey->entries, *word.direct_callee, credit);
            if (word.flow == WordFlow::Call || word.flow == WordFlow::CompactCall) return;
            // A tail transfer delegates the eventual return to another body.
            const bool returns = word.effects.reads.test(31) && !word.direct_callee;
            HazardBoundaries::meet(survey->continuations, function_, returns ? credit : 0);
        };
        const auto destinations = [&](const IssuedInstruction& word) {
            for (const auto& target : word.targets) {
                if (auto dest = labels.find(target); dest != labels.end()) enqueue(dest->second, audit.state_);
            }
        };
        while (!queue.empty()) {
            auto i = queue.front();
            queue.pop_front();
            audit.state_ = states.at(i);
            for (; i < positions.size(); ++i) {
                const auto& word = std::get<IssuedInstruction>(code_[positions[i]]);
                const bool leaving = word.flow != WordFlow::Next &&
                    (word.flow == WordFlow::Call || word.flow == WordFlow::CompactCall ||
                     word.targets.empty() || std::ranges::any_of(word.targets,
                         [&](const auto& target) { return !labels.contains(target); }));
                if (auto gap = audit.issue(word, positions[i], positions[i], leaving)) return gap;
                if (word.flow == WordFlow::Next) {
                    if (!entries.contains(i + 1)) continue;
                    enqueue(i + 1, audit.state_);
                    break;
                }
                if (!has_slot(word.flow)) {
                    if (leaving) {
                        if (auto gap = audit.exit_gap()) return gap;
                        outgoing(word);
                    }
                    if (word.flow == WordFlow::CompactCall) {
                        destinations(word);
                        continuation(word);
                    }
                    if (word.flow == WordFlow::CompactConditional || word.flow == WordFlow::CompactCall)
                        enqueue(i + 1, audit.state_);
                    if (word.flow != WordFlow::CompactCall)
                        destinations(word);
                    break;
                }
                if (i + 1 == positions.size()) break;
                if (word.flow == WordFlow::Annulled) enqueue(i + 2, audit.state_);
                const auto& slot = std::get<IssuedInstruction>(code_[positions[i + 1]]);
                if (auto gap = audit.issue(slot, positions[i + 1], positions[i])) return gap;
                if (leaving) {
                    if (auto gap = audit.exit_gap()) return gap;
                    outgoing(word);
                }
                if (word.flow == WordFlow::Call) {
                    destinations(word);
                    continuation(word);
                    enqueue(i + 2, audit.state_);
                } else {
                    if (word.flow == WordFlow::Conditional) enqueue(i + 2, audit.state_);
                    destinations(word);
                }
                break;
            }
        }
        return {};
    }

public:
    bool survey(HazardBoundaries& group) const {
        return !edge_gap(&group);
    }

    void pad_edges() {
        while (const auto gap = edge_gap()) {
            unsigned paid = 0;
            const auto at = gap->position + gap->after();
            while (gap->after() ? at + paid < code_.size() : paid < at) {
                const auto i = gap->after() ? at + paid : at - paid - 1;
                const auto* prior = std::get_if<IssuedInstruction>(&code_[i]);
                if (!prior || prior->padding == HazardGap::None) break;
                ++paid;
            }
            if (paid > gap_limit_) {
                invalid_ = "unsatisfiable hazard on a control-flow edge";
                return;
            }
            const auto& anchor = std::get<IssuedInstruction>(code_[gap->position]);
            auto pad = make_padding(gap->reason, anchor);
            code_.insert(code_.begin() + static_cast<std::ptrdiff_t>(at), std::move(pad));
        }
    }

    template<typename ValidOperands>
    std::string verify(ValidOperands valid_operands) const {
        if (!invalid_.empty()) return invalid_;
        HazardPass audit(target_, execution_barrier_, stages_);
        audit.begin(forms_);
        WordFlow previous = WordFlow::Next;
        std::streamoff offset = 0;
        for (const auto& record : code_) {
            const auto* word = std::get_if<IssuedInstruction>(&record);
            if (!word) continue;
            if (word->opcode.value >= target_.instruction_costs.size() ||
                target_.instruction_costs[word->opcode.value].name != word->mnemonic ||
                word->width != 1 || !word->effects.in(HazardEvent::Instruction))
                return "invalid issued word '" + std::string(word->mnemonic) + "'";
            if (!valid_operands(*word)) return "invalid issued operands for '" +
                std::string(word->mnemonic) + " " + word->operands + "'";
            if (word->directive_offset < offset) return "issued directive boundaries are out of order";
            offset = word->directive_offset;
            if (has_slot(previous) && (word->padding != HazardGap::None || word->flow != WordFlow::Next))
                return "invalid issued delay slot before '" + std::string(word->mnemonic) + "'";
            if (previous == WordFlow::CompactConditional && word->flow != WordFlow::Next)
                return "invalid issued forbidden slot before '" + std::string(word->mnemonic) + "'";
            const auto gap = audit.required(*word);
            if (gap != HazardGap::None)
                return std::string(gap_name(gap)) + " before '" + std::string(word->mnemonic) + "'";
            audit.advance(*word);
            if (word->effects.result_at_resume) audit.clear_delayed_result();
            previous = word->flow;
        }
        if (has_slot(previous)) return "issued transfer lacks its slot";
        if (const auto gap = edge_gap()) {
            const auto& word = std::get<IssuedInstruction>(code_[gap->position]);
            return std::string(gap_name(gap->reason)) + " on an edge to '" + std::string(word.mnemonic) + "'";
        }
        return {};
    }

private:
    const TargetInfo& target_;
    bool execution_barrier_;
    const HazardStages* stages_;
    const HazardBoundaries* boundaries_{};
    hir::FunctionId function_{};
    bool survey_{};
    std::span<const InstructionEntry* const> forms_;
    std::vector<PlannedCode> code_;
    unsigned gap_limit_{};
    std::string invalid_;
    State state_;
    std::optional<Slot> slot_;
    WordFlow previous_flow_{WordFlow::Next};
};

} // namespace cross::mips
