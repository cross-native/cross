// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/mips/relaxation.hpp"

namespace cross::mips {

namespace {

std::vector<std::size_t> measure(std::span<const PlannedCode> code, unsigned entry_alignment,
                                 unsigned phase, unsigned& max_alignment) {
    native::BranchLayout<std::string_view> layout;
    std::int64_t pc = phase & ~(entry_alignment - 1);
    unsigned part = 0;
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (const auto* label = std::get_if<PlannedLabel>(&code[i])) {
            layout.bind(label->name, {part, pc});
        } else if (const auto* data = std::get_if<LayoutDirective>(&code[i])) {
            if (data->new_part) {
                ++part;
                pc = phase; // Cold sections begin on a word boundary.
            }
            max_alignment = std::max(max_alignment, data->alignment);
            pc = (pc + data->alignment - 1) & -std::int64_t(data->alignment);
            pc += data->bytes;
        } else {
            const auto& word = std::get<IssuedInstruction>(code[i]);
            if (word.form && !word.targets.empty() && !word.field_ends.empty()) {
                const auto& type = word.form->operands[word.field_ends.size() - 1].type;
                const auto id = static_cast<OperandTypeId>(type.id);
                if (id == OperandTypeId::PcRelative19) {
                    layout.branch(i, {part, pc}, word.targets.front(), -(1 << 20), 1 << 20);
                } else if (id == OperandTypeId::Branch || id == OperandTypeId::Branch21 || id == OperandTypeId::Branch26) {
                    const auto reach = std::int64_t{2} << type.relocated_bits;
                    layout.branch(i, {part, pc + 4}, word.targets.front(), -reach, reach);
                } else if (id == OperandTypeId::Jump) {
                    // Placement of a small-model section obeys JUMP26. No
                    // placement can encode two PCs a whole region apart.
                    const auto region = std::int64_t{4} << type.relocated_bits;
                    layout.branch(i, {part, pc + 4}, word.targets.front(), 4 - region, region, true);
                }
            }
            pc += word.width * 4;
        }
    }
    return layout.overflows();
}

std::string_view inverse_branch(std::string_view mnemonic) {
    constexpr std::pair<std::string_view, std::string_view> pairs[] = {
        {"beq", "bne"}, {"beqz", "bnez"}, {"bltz", "bgez"}, {"blez", "bgtz"},
        {"bc1t", "bc1f"}, {"bc1eqz", "bc1nez"}, {"beqzc", "bnezc"},
        {"beqc", "bnec"}, {"bltc", "bgec"}, {"bltuc", "bgeuc"},
        {"bltzc", "bgezc"}, {"blezc", "bgtzc"}, {"bovc", "bnvc"},
        {"bbit0", "bbit1"}, {"bbit032", "bbit132"},
    };
    for (auto [a, b] : pairs) {
        if (mnemonic == a) return b;
        if (mnemonic == b) return a;
    }
    return {};
}

using Labels = std::unordered_map<std::string_view, std::size_t>;
using RegisterMask = decltype(WordEffects::reads);

// Whether a path from `start` reads one of `registers`, none of which
// survives a call, before it writes that register.
bool live_at(std::span<const PlannedCode> code, const Labels& labels, std::size_t start,
             const RegisterMask& registers) {
    std::vector<bool> seen(code.size());
    std::vector<std::size_t> pending{start};
    while (!pending.empty()) {
        auto at = pending.back();
        pending.pop_back();
        for (; at < code.size() && !seen[at]; ++at) {
            seen[at] = true;
            const auto* word = std::get_if<IssuedInstruction>(&code[at]);
            if (!word) continue;
            if ((word->effects.reads & registers).any()) return true;
            if ((word->effects.writes & registers).any()) break;
            if (word->flow == WordFlow::Next) continue;
            bool written = false;
            if (word->form->delay_slot) {
                do ++at; while (!std::holds_alternative<IssuedInstruction>(code[at]));
                const auto& slot = std::get<IssuedInstruction>(code[at]).effects;
                if ((slot.reads & registers).any()) return true;
                written = (slot.writes & registers).any();
            }
            const bool falls = word->flow == WordFlow::Conditional || word->flow == WordFlow::Annulled ||
                               word->flow == WordFlow::CompactConditional;
            if (!written && (falls || word->flow == WordFlow::Jump || word->flow == WordFlow::CompactJump)) {
                for (const auto& target : word->targets)
                    if (const auto to = labels.find(target); to != labels.end()) pending.push_back(to->second);
            }
            // The fallthrough edge annuls a likely branch's slot.
            if (!falls || (written && word->flow != WordFlow::Annulled)) break;
        }
    }
    return false;
}

void expand_branches(HazardPass& hazards, const MakeWord& make, const LongJump& long_jump,
                     const NewLabel& new_label, std::span<const std::size_t> sites) {
    auto code = hazards.take_code();
    std::vector<PlannedCode> expanded;
    expanded.reserve(code.size() + sites.size() * 6);
    // A fixed scratch register, a naked interface or a comparison result
    // that the destination reads can rule out address materialization.
    // Preserve that contract by chaining local branches.
    std::unordered_map<std::size_t, std::vector<PlannedCode>> islands;
    std::unordered_map<std::size_t, std::string> through;
    std::vector<std::vector<IssuedInstruction>> jumps;
    Labels labels;
    std::vector<std::size_t> safe;
    for (auto index : sites) {
        const auto& word = std::get<IssuedInstruction>(code[index]);
        const auto id = word.form->operands[word.field_ends.size() - 1].type.id;
        jumps.push_back(long_jump(word.targets.front(), static_cast<OperandTypeId>(id) == OperandTypeId::Jump));
        RegisterMask scratch;
        for (const auto& step : jumps.back()) scratch |= step.effects.writes;
        if (!jumps.back().empty() && scratch.none()) continue;
        if (labels.empty()) {
            bool after_transfer = false;
            for (std::size_t n = 0; n < code.size(); ++n) {
                if (const auto* label = std::get_if<PlannedLabel>(&code[n])) labels[label->name] = n;
                if (const auto* insn = std::get_if<IssuedInstruction>(&code[n])) {
                    if (!after_transfer) safe.push_back(n);
                    after_transfer = insn->flow != WordFlow::Next;
                }
            }
        }
        const auto to = labels.at(word.targets.front());
        if (!jumps.back().empty() && !live_at(code, labels, to, scratch)) continue;
        const auto at = *std::lower_bound(safe.begin(), safe.end(), (index + to) / 2);
        const auto& near = std::get<IssuedInstruction>(code[at]);
        auto& pool = islands[at];
        const auto stub = new_label(), after = new_label();
        through.emplace(index, stub);
        const auto emit = [&](std::string_view op, std::string_view operands = {}) {
            auto hop = make(op, operands);
            hop.directive_offset = near.directive_offset;
            hop.block = near.block;
            pool.emplace_back(std::move(hop));
        };
        emit("b", after);
        emit("nop");
        pool.emplace_back(PlannedLabel{stub, false, near.directive_offset});
        emit("b", word.targets.front());
        emit("nop");
        pool.emplace_back(PlannedLabel{after, false, near.directive_offset});
    }
    std::size_t site = 0;
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (auto it = islands.find(i); it != islands.end())
            for (auto& item : it->second) expanded.push_back(std::move(item));
        if (site == sites.size() || i != sites[site]) {
            expanded.push_back(std::move(code[i]));
            continue;
        }
        ++site;
        auto& original = std::get<IssuedInstruction>(code[i]);
        const auto dest = original.targets.front();
        auto offset = original.directive_offset;
        const auto block = original.block;
        const auto place = [&](IssuedInstruction word) -> IssuedInstruction& {
            word.block = block;
            word.directive_offset = offset;
            expanded.emplace_back(std::move(word));
            return std::get<IssuedInstruction>(expanded.back());
        };
        const auto emit = [&](std::string_view op, std::string_view operands = {}) -> IssuedInstruction& {
            return place(make(op, operands));
        };
        const auto label = [&](const std::string& name) {
            expanded.emplace_back(PlannedLabel{name, false, offset});
        };
        const auto retarget = [&](std::string_view op, const std::string& target) {
            const auto last = original.field(original.field_ends.size() - 1);
            auto& word = emit(op, original.operands.substr(0, original.operands.size() - last.size()) + target);
            word.effects = original.effects;
        };
        if (const auto via = through.find(i); via != through.end()) {
            const auto op = original.mnemonic;
            retarget(op == "j" ? "b" : op == "jal" ? "bal" : op, via->second);
            continue;
        }
        auto& jump = jumps[site - 1];
        const bool direct = jump.size() == 1;
        const auto transfer = [&] {
            for (auto& word : jump) place(std::move(word));
        };
        const auto after = new_label();
        const bool slot = original.form->delay_slot;
        const bool exposed_slot = slot && !std::holds_alternative<IssuedInstruction>(code.at(i + 1));
        const bool plain_jump = original.form->control == InstructionControlEffect::UnconditionalBranch &&
                                original.flow != WordFlow::Call && original.flow != WordFlow::CompactCall;
        const auto op = original.mnemonic;
        const auto inverse = inverse_branch(original.form->likely ? op.substr(0, op.size() - 1) : op);
        if (!exposed_slot && (plain_jump || !inverse.empty())) {
            if (!plain_jump) {
                retarget(inverse, after);
                if (original.form->likely || !slot) emit("nop"); // Annulled or compact forbidden slot.
            }
            if (plain_jump && direct) {
                transfer();
                if (!slot) emit("nop");
                continue; // The old slot stays at the next position.
            }
            if (original.form->likely && direct) {
                // The old likely slot executes only on the path taking J.
                transfer();
                auto& donor = std::get<IssuedInstruction>(code[++i]);
                offset = donor.directive_offset;
                expanded.emplace_back(std::move(donor));
                label(after);
                continue;
            }
            if (slot) {
                auto& donor = std::get<IssuedInstruction>(code[++i]);
                offset = donor.directive_offset;
                // An unconditional transfer must execute its slot before
                // the address scratch is overwritten.
                expanded.emplace_back(std::move(donor));
            }
            transfer();
            emit("nop");
            if (!plain_jump) label(after);
        } else {
            // Keep a link's continuation, a separately targeted slot, and
            // a model-specific predicate intact. Enter the veneer only
            // through the original transfer, which retains its own slot.
            const auto stub = new_label();
            emit("b", after);
            emit("nop");
            label(stub);
            transfer();
            emit("nop");
            label(after);
            retarget(op, stub);
        }
    }
    hazards.rebuild(std::move(expanded));
}

} // namespace

std::vector<std::size_t> branch_overflows(std::span<const PlannedCode> code, unsigned entry_alignment) {
    // A patch cell can demand stronger alignment than the section entry.
    // Test each possible entry residue so linker placement is immaterial.
    unsigned max_alignment = 4;
    auto sites = measure(code, entry_alignment, 0, max_alignment);
    for (unsigned phase = 4; phase < max_alignment; phase += 4) {
        const auto extra = measure(code, entry_alignment, phase, max_alignment);
        sites.insert(sites.end(), extra.begin(), extra.end());
    }
    if (max_alignment > 4) {
        std::ranges::sort(sites);
        sites.erase(std::unique(sites.begin(), sites.end()), sites.end());
    }
    return sites;
}

void relax_issued_branches(HazardPass& hazards, const MakeWord& make, const LongJump& long_jump,
                           const NewLabel& new_label, unsigned entry_alignment) {
    native::relax_branches([&] { return branch_overflows(hazards.code(), entry_alignment); },
        [&](const auto& sites) { expand_branches(hazards, make, long_jump, new_label, sites); });
}

} // namespace cross::mips
