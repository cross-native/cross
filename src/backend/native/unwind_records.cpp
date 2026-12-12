// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/unwind_records.hpp"
#include "target/assembly_format.hpp"

#include <algorithm>
#include <bit>
#include <limits>

namespace cross::native {
namespace {

std::vector<unsigned> resolve(const std::vector<std::string>& list, const UnwindRegister& number) {
    std::vector<unsigned> result;
    for (const auto& name : list) result.push_back(number(name).value_or(~0U));
    return result;
}

std::optional<std::int64_t> index_of(const std::vector<unsigned>& list, unsigned reg) {
    const auto found = std::ranges::find(list, reg);
    if (found == list.end()) return {};
    return found - list.begin();
}

bool same_rules(const CfiState& a, const CfiState& b) {
    return a.cfa_register == b.cfa_register && a.cfa_offset == b.cfa_offset &&
           a.anchor_home == b.anchor_home && a.frame_register == b.frame_register &&
           std::ranges::is_permutation(a.saves, b.saves);
}

} // namespace

std::string unwind_label_prefix(ObjectFormat format, const hir::Function& entity) {
    return assembly_local_prefix(format) + "cross.unwind." + hir::label_stem(entity);
}

SaveOrder::SaveOrder(const UnwindEntry& entry, const UnwindRegister& number, bool downward)
    : order_(resolve(entry.registers, number)) {
    if ((entry.stride < 0) != downward) std::ranges::reverse(order_);
}

std::size_t SaveOrder::rank(unsigned reg) const {
    return static_cast<std::size_t>(std::ranges::find(order_, reg) - order_.begin());
}

UnwindRecords::UnwindRecords(const UnwindEntry& entry, ObjectFormat format, Diagnostics& diagnostics,
                             SourceLocation location, unsigned sp, unsigned ra, const UnwindRegister& number,
                             std::optional<std::int64_t> incoming_ra)
    : entry_(entry), format_(format), diagnostics_(diagnostics), location_(location), ra_(ra),
      incoming_ra_(incoming_ra),
      cfa_(entry.cfa_registers ? resolve(*entry.cfa_registers, number) : std::vector{sp}),
      frame_(resolve(entry.frame_registers, number)), registers_(resolve(entry.registers, number)) {
    for (const auto& field : entry.fields)
        field_registers_.push_back(field.fact == UnwindFact::Save ? number(field.reg) : std::nullopt);
}

void UnwindRecords::error(const std::string& message) {
    if (!failed_) diagnostics_.error(location_, "unwind entry '" + entry_.canonical_name + "': " + message);
    failed_ = true;
}

std::string UnwindRecords::label(std::size_t index) const {
    return stem_ + "." + std::to_string(index);
}

void UnwindRecords::begin(std::ostream& out, std::string stem, const CfiState& body, bool asynchronous) {
    stem_ = std::move(stem);
    states_.clear();
    if (!entry_.ranges) {
        if (asynchronous) error("function granularity cannot describe -fasynchronous-unwind-tables");
        states_.push_back(body);
    }
    out << label(0) << ":\n";
}

void UnwindRecords::instruction(std::ostream& out, const CfiState& state) {
    if (!entry_.ranges || (!states_.empty() && same_rules(states_.back(), state))) return;
    if (!states_.empty()) out << label(states_.size()) << ":\n";
    states_.push_back(state);
}

void UnwindRecords::end(std::ostream& out, std::string_view symbol, bool auto_align) {
    if (states_.empty() || failed_) return;
    out << label(states_.size()) << ":\n";
    if (format_ == ObjectFormat::Elf) {
        out << ".pushsection \"" << entry_.section << "\",\"ao\",@progbits," << label(0) << '\n';
    } else if (format_ == ObjectFormat::Coff) {
        out << ".pushsection \"" << entry_.section << "\",\"dr\",associative," << symbol << '\n';
    } else {
        const auto [section, attributes] = named_section_properties(format_,
            {entry_.section, AssemblySectionKind::ReadOnlyData, true});
        if (attributes != "regular" && attributes != "regular,live_support")
            return error("expected a regular Mach-O section for unwind records");
        out << ".pushsection " << section.substr(sizeof(".section ") - 1) << ",regular,live_support\n";
    }
    const auto width = std::ranges::max_element(entry_.fields, {}, &UnwindField::width)->width;
    out << ".p2align " << std::countr_zero(width) << '\n';
    // GNU MIPS as implicitly aligns each data directive until .align 0.
    if (auto_align) out << ".align 0\n";
    if (format_ == ObjectFormat::MachO) out << "l" << stem_ << ":\n";
    for (std::size_t i = 0; i < states_.size() && !failed_; ++i) row(out, states_[i], i);
    out << ".popsection\n";
}

void UnwindRecords::row(std::ostream& out, const CfiState& state, std::size_t index) {
    if (state.anchor_home) return error("cannot describe an anchored CFA loaded from memory");
    const auto cfa = index_of(cfa_, state.cfa_register);
    if (!cfa) return error("CFA register is not in cfa_registers");
    std::optional<std::int64_t> frame, distance;
    if (state.frame_register) {
        frame = index_of(frame_, state.frame_register->first);
        if (!frame) return error("frame register is not in frame_registers");
        distance = state.frame_register->second;
    }
    const auto home = [&](unsigned reg) -> std::optional<std::int64_t> {
        for (const auto& [saved, offset] : state.saves)
            if (saved == reg) return offset;
        return reg == ra_ ? incoming_ra_ : std::nullopt;
    };
    if (entry_.all_saves) {
        for (const auto& save : state.saves) {
            if (save.first == ra_ && incoming_ra_) continue;
            if (!index_of(registers_, save.first))
                return error("all_saves requires saved register " + std::to_string(save.first) + " in registers");
        }
    }
    std::uint64_t mask{};
    bool overflow = false;
    std::optional<std::int64_t> base, previous;
    for (std::size_t bit = 0; bit < registers_.size(); ++bit) {
        const auto offset = home(registers_[bit]);
        if (!offset) continue;
        if (bit >= 64) overflow = true;
        else mask |= std::uint64_t{1} << bit;
        if (!base) base = offset;
        if (entry_.stride && previous && *offset - *previous != entry_.stride)
            return error("cannot place '" + entry_.registers[bit] + "' at the requested save_order and save_stride");
        previous = offset;
    }

    for (std::size_t i = 0; i < entry_.fields.size(); ++i) {
        const auto& field = entry_.fields[i];
        const auto fail = [&](const std::string& why) { error("field '" + field.name + "' " + why); };
        out << (field.width == 1 ? "\t.byte " : field.width == 2 ? "\t.short " :
                field.width == 4 ? "\t.long " : "\t.quad ");
        using enum UnwindFact;
        std::optional<std::int64_t> value;
        switch (field.fact) {
        case Start: case End:
            if (field.scale != 1) return fail("cannot scale a relocatable address");
            out << label(index + (field.fact == End)) << (field.pc_relative ? "-." : "") << '\n';
            continue;
        case Length:
            out << '(' << label(index + 1) << '-' << label(index) << ')';
            if (field.scale != 1) out << '/' << field.scale;
            out << '\n';
            continue;
        case CfaRegister: value = cfa; break;
        case CfaOffset: value = state.cfa_offset; break;
        case FrameRegister: value = frame; break;
        case FrameOffset: value = distance; break;
        case ReturnAddress: value = home(ra_); break;
        case SavedMask:
            if (overflow) return fail("does not fit saved_mask");
            value = std::bit_cast<std::int64_t>(mask);
            break;
        case SaveBase: value = base; break;
        case Save:
            if (field_registers_[i]) value = home(*field_registers_[i]);
            break;
        }
        if (!value) {
            if (!field.absent) return fail("requires an absent value");
            if (field.is_signed) out << std::bit_cast<std::int64_t>(*field.absent);
            else out << *field.absent;
        } else {
            const bool negative = field.fact != SavedMask && *value < 0;
            auto magnitude = static_cast<std::uint64_t>(*value);
            if (negative) magnitude = -magnitude;
            if (magnitude % field.scale) return fail("is not a multiple of scale");
            magnitude /= field.scale;
            const auto bits = field.width * 8 - unsigned(field.is_signed);
            if (negative ? !field.is_signed || magnitude > (std::uint64_t{1} << bits)
                         : bits < 64 && magnitude >= (std::uint64_t{1} << bits))
                return fail("does not fit its width after scale");
            if (negative) out << '-';
            out << magnitude;
        }
        out << '\n';
    }
}

} // namespace cross::native
