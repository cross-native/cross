// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/instructions.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <bitset>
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
    Next, Conditional, Annulled, Jump, Call, NoSlot,
};

struct HazardAccess {
    std::string resource;
    unsigned stage{};
    bool writes{};
};

struct WordEffects {
    std::bitset<5> events;
    std::bitset<64> registers;
    std::optional<machine::PhysicalRegisterId> delayed_result;
    std::vector<HazardAccess> resources;
    bool fr0_pair{};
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

struct PlannedWord {
    enum class Kind : std::uint8_t { Instruction, Encoded, MacroContinuation, Padding };

    std::string mnemonic;
    std::string operands;
    std::string branch_target;
    std::optional<std::uint32_t> encoding;
    WordEffects effects;
    std::streamoff directive_offset{};
    machine::BlockId block;
    unsigned width{1};
    WordFlow flow{WordFlow::Next};
    Kind kind{Kind::Instruction};
    Instruction padding{Instruction::Nop};

    bool nop() const {
        return kind == Kind::Padding ? padding == Instruction::Nop : mnemonic == "nop";
    }
};

struct PlannedLabel {
    std::string name;
};

using PlannedCode = std::variant<PlannedWord, PlannedLabel>;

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
        const auto& word = std::get<PlannedWord>(record);
        if (short_back_edge && !word.nop()) filled.insert(short_back_edge->value);
        short_back_edge.reset();
        if (word.flow == WordFlow::Conditional || word.flow == WordFlow::Annulled) {
            const auto target = labels.find(word.branch_target);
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

class HazardPass {
public:
    explicit HazardPass(const TargetInfo& target, bool execution_barrier)
        : target_(target), execution_barrier_(execution_barrier) {}

    void begin(std::span<const InstructionEntry* const> forms) {
        forms_ = forms;
        code_.clear();
        pending_.clear();
        delayed_.reset();
        fcc_ = fcsr_ = multiply_ = false;
        hilo_ = 0;
        previous_flow_ = WordFlow::Next;
        seed_entry();
    }

    // Resolve each prefix before attaching its debug rows. The printer
    // receives the complete plan after the last word is lowered.
    std::span<PlannedCode> append(PlannedWord word) {
        if (word.effects.writes_hilo && hilo_ &&
            previous_flow_ != WordFlow::Next && previous_flow_ != WordFlow::NoSlot) {
            // A transfer has already paid one instruction of the HI/LO
            // gap. Put the remaining NOP before it to keep the slot intact.
            const auto transfer = std::find_if(code_.rbegin(), code_.rend(),
                [](const auto& record) { return std::holds_alternative<PlannedWord>(record); });
            auto padding = make_padding(Instruction::Nop, std::get<PlannedWord>(*transfer));
            code_.insert(transfer.base() - 1, std::move(padding));
            --hilo_;
        }
        const auto first = code_.size();
        inspect(word);
        code_.emplace_back(std::move(word));
        return std::span(code_).subspan(first);
    }

    void place_label(std::string name) {
        code_.emplace_back(PlannedLabel{std::move(name)});
    }

    void finish_delayed_result(std::optional<machine::PhysicalRegisterId> result) {
        last_effects().delayed_result = result;
        delayed_ = result;
    }

    void resume_delayed_result() {
        last_effects().result_at_resume = true;
        delayed_.reset();
    }

    unsigned hilo_spacing() const { return hilo_; }
    const std::vector<PlannedCode>& code() const { return code_; }

private:
    WordEffects& last_effects() {
        return std::get<PlannedWord>(code_.back()).effects;
    }

    struct Pending {
        std::string resource;
        unsigned stage{};
        unsigned separated{};
        unsigned required{};
        std::span<const HazardEvent> unseparated_by;
        bool class_write{};
    };

    static bool resource_family(std::string_view resource, const HazardFact& use) {
        if (!use.operand) return resource == use.resource;
        return resource.starts_with(use.resource) &&
            resource.size() > use.resource.size() && resource[use.resource.size()] == '.';
    }

    unsigned requirement(std::string_view resource, unsigned stage, bool class_write) const {
        unsigned result = 0;
        const auto consider = [&](const HazardFact& use) {
            if (resource_family(resource, use) && stage > use.stage + 1)
                result = std::max(result, stage - use.stage - 1);
        };
        for (const auto& event : target_.hazard_events) {
            if (!event.writes) consider(event.fact);
        }
        if (class_write) {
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

    void write(std::string_view resource, unsigned stage, bool class_write,
               std::span<const HazardEvent> unseparated_by = {}, unsigned separated = 0) {
        const auto required = requirement(resource, stage, class_write);
        if (required <= separated) return;
        std::erase_if(pending_, [&](const Pending& pending) {
            return pending.resource == resource;
        });
        pending_.push_back({std::string(resource), stage, separated, required,
                            unseparated_by, class_write});
    }

    // At function entry and on the continuation after a call's slot, the
    // external transfer paid one instruction of class-write separation.
    void seed_entry() {
        for (const auto& event : target_.hazard_events) {
            if (event.writes)
                write(event.fact.resource, event.fact.stage, true, event.unseparated_by, 1);
        }
    }

    void separate(const WordEffects& effects, WordFlow flow) {
        for (auto& pending : pending_) {
            if (std::ranges::none_of(pending.unseparated_by, [&](HazardEvent event) {
                    return effects.in(event);
                })) {
                ++pending.separated;
            }
        }
        std::erase_if(pending_, [](const Pending& pending) {
            return pending.separated >= pending.required;
        });
        if (previous_flow_ == WordFlow::Call) seed_entry();
        previous_flow_ = flow;
    }

    static PlannedWord make_padding(Instruction opcode, const PlannedWord& before) {
        PlannedWord padding;
        padding.kind = PlannedWord::Kind::Padding;
        padding.padding = opcode;
        padding.directive_offset = before.directive_offset;
        padding.block = before.block;
        padding.effects.events.set(static_cast<unsigned>(HazardEvent::Instruction));
        return padding;
    }

    void pad(Instruction opcode, const PlannedWord& before) {
        auto padding = make_padding(opcode, before);
        separate(padding.effects, padding.flow);
        code_.emplace_back(std::move(padding));
    }

    void pad_architecture(const PlannedWord& before) {
        pad(Instruction::Nop, before);
        if (hilo_) --hilo_;
    }

    void resolve_resources(const PlannedWord& word) {
        if (pending_.empty()) return;
        unsigned execution = 0;
        unsigned other = 0;
        const auto need = [&](const Pending& pending, unsigned count) {
            auto& needed = pending.class_write ? other : execution;
            needed = std::max(needed, count);
        };
        const auto use = [&](std::string_view resource, unsigned stage) {
            for (const auto& pending : pending_) {
                if (pending.resource == resource &&
                    pending.stage > stage + 1 + pending.separated) {
                    need(pending, pending.stage - stage - 1 - pending.separated);
                }
            }
        };
        for (const auto& event : target_.hazard_events) {
            if (!event.writes && word.effects.in(event.event))
                use(event.fact.resource, event.fact.stage);
        }
        for (const auto& access : word.effects.resources) {
            if (!access.writes) use(access.resource, access.stage);
        }
        // The transfer and its slot separate a pending class or execution
        // write from a consumer beyond the bundle.
        if (word.flow != WordFlow::Next) {
            for (const auto& pending : pending_) {
                if (pending.required > pending.separated + 1)
                    need(pending, pending.required - pending.separated - 1);
            }
        }
        if (execution && execution_barrier_) {
            pad(Instruction::Ehb, word);
            std::erase_if(pending_, [](const Pending& pending) {
                return !pending.class_write;
            });
            execution = 0;
            if (other) --other;
        }
        for (auto count = std::max(execution, other); count != 0; --count)
            pad(Instruction::Nop, word);
    }

    void record_writes(const WordEffects& effects) {
        for (const auto& event : target_.hazard_events) {
            if (event.writes && effects.in(event.event))
                write(event.fact.resource, event.fact.stage, true, event.unseparated_by);
        }
        for (const auto& access : effects.resources) {
            if (access.writes) write(access.resource, access.stage, false);
        }
    }

    void inspect(const PlannedWord& word) {
        const auto& effects = word.effects;
        switch (word.kind) {
        case PlannedWord::Kind::MacroContinuation:
            // The unsplit LI counted as one instruction. Preserve its
            // separation until the two words can be scheduled independently.
            return;
        case PlannedWord::Kind::Encoded:
            if (delayed_ || fcc_) {
                pad_architecture(word);
                delayed_.reset();
                fcc_ = false;
            }
            separate(effects, word.flow);
            multiply_ = false;
            if (hilo_) --hilo_;
            return;
        case PlannedWord::Kind::Padding:
            return;
        case PlannedWord::Kind::Instruction:
            break;
        }

        resolve_resources(word);
        if (delayed_) {
            const auto reg = delayed_->value;
            if (effects.registers.test(reg) ||
                (reg >= 32 && effects.fr0_pair && effects.registers.test(reg ^ 1U))) {
                pad_architecture(word);
            }
        }
        if (fcc_ && effects.reads_fcc) pad_architecture(word);
        if (multiply_ && effects.fp_multiply) pad_architecture(word);
        if (effects.writes_hilo) {
            while (hilo_) pad_architecture(word);
        } else if (hilo_) {
            --hilo_;
        }
        if (fcsr_ && effects.in(HazardEvent::Coprocessor)) pad_architecture(word);

        separate(effects, word.flow);
        record_writes(effects);
        delayed_ = effects.result_at_resume ? std::nullopt : effects.delayed_result;
        fcc_ = effects.writes_fcc;
        fcsr_ = effects.writes_fcsr;
        multiply_ = effects.fp_multiply;
        if (effects.reads_hilo) hilo_ = 2;
    }

    const TargetInfo& target_;
    bool execution_barrier_;
    std::span<const InstructionEntry* const> forms_;
    std::vector<PlannedCode> code_;
    std::vector<Pending> pending_;
    std::optional<machine::PhysicalRegisterId> delayed_;
    WordFlow previous_flow_{WordFlow::Next};
    unsigned hilo_{};
    bool fcc_{};
    bool fcsr_{};
    bool multiply_{};
};

} // namespace cross::mips
