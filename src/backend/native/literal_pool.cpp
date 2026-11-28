// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/literal_pool.hpp"

#include <algorithm>
#include <bit>
#include <ostream>

namespace cross::native {
namespace {

using Kind = machine::LiteralPoolKind;

unsigned alignment(const machine::LiteralPoolOperand& literal) {
    switch (literal.kind) {
    case Kind::Vector:
    case Kind::BytePattern: return std::clamp(std::bit_floor(literal.value.mode.bits / 8U), 16U, 64U);
    case Kind::Integer:
    case Kind::Floating: return literal.value.mode.bits == 32 ? 4 : 8;
    }
    return 1;
}

void emit_literal(std::ostream& out, const machine::LiteralPoolOperand& literal) {
    const auto& value = literal.value;
    if (literal.kind == Kind::BytePattern) {
        for (unsigned offset = 0; offset < value.mode.bits; offset += 128) {
            out << "\t.byte ";
            for (unsigned i = 0; i < 16; ++i) {
                if (i) out << ',';
                const auto word = i < 8 ? value.value : value.high;
                out << ((word >> (8U * (i % 8))) & 255);
            }
            out << '\n';
        }
        return;
    }
    if (literal.kind != Kind::Vector) {
        out << (value.mode.bits == 32 ? "\t.long " : "\t.quad ") << value.value << '\n';
        return;
    }
    out << "\t.quad " << value.value << '\n';
    if (value.mode.bits > 64) out << "\t.quad " << value.high << '\n';
    for (const auto word : literal.trailing_words) out << "\t.quad " << word << '\n';
}

} // namespace

bool LiteralPool::matches(const Entry& entry, const machine::LiteralPoolOperand& operand) {
    const auto& literal = entry.literal;
    if (literal.kind != operand.kind) return false;
    if (literal.kind == Kind::BytePattern)
        return literal.value.value == operand.value.value && literal.value.high == operand.value.high;
    return literal.value == operand.value && literal.trailing_words == operand.trailing_words;
}

void LiteralPool::intern(const machine::LiteralPoolOperand& operand, std::string_view prefix,
                         std::size_t& next_vector) {
    const auto matches_operand = [&](const Entry& entry) { return matches(entry, operand); };
    if (const auto found = std::ranges::find_if(entries_, matches_operand); found != entries_.end()) {
        if (operand.kind == Kind::BytePattern)
            found->literal.value.mode.bits = std::max(found->literal.value.mode.bits, operand.value.mode.bits);
        return;
    }
    if (operand.kind == Kind::Floating && shared_ && std::ranges::any_of(*shared_, matches_operand)) return;
    std::string label;
    if (operand.kind == Kind::Vector) label = std::string(prefix) + ".vector." + std::to_string(next_vector++);
    if (operand.kind == Kind::BytePattern) label = std::string(prefix) + ".swap16";
    entries_.push_back({operand, std::move(label)});
}

void LiteralPool::prepare(const machine::Function& function, const hir::Function& entity,
                          std::string_view prefix, bool split_section, bool include_rematerialized) {
    function_ = &function;
    entity_ = &entity;
    split_section_ = split_section;
    shared_ = split_section ? nullptr : &unit_entries_[entity.unit_index];
    entries_.clear();
    std::size_t next_vector = 0;
    if (include_rematerialized)
        for (const auto& immediate : function.rematerialized_immediates)
            if (immediate && immediate->value && (immediate->mode.bits == 32 || immediate->mode.bits == 64))
                intern({*immediate, {}, 0, Kind::Floating}, prefix, next_vector);
    for (const auto& block : function.blocks)
        for (const auto& instruction : block.instructions)
            for (const auto& operand : instruction.operands)
                if (const auto* literal = std::get_if<machine::LiteralPoolOperand>(&operand))
                    intern(*literal, prefix, next_vector);

    // Preserve the order of equal-width entries and keep wide entries first
    // within each kind so consecutive entries need no padding.
    std::stable_sort(entries_.begin(), entries_.end(), [](const Entry& left, const Entry& right) {
        if (left.literal.kind != right.literal.kind) return left.literal.kind > right.literal.kind;
        return left.literal.value.mode.bits > right.literal.value.mode.bits;
    });
    std::size_t next_float = 0;
    for (auto& entry : entries_) {
        if (entry.literal.kind != Kind::Floating) continue;
        entry.label = std::string(prefix) + ".float." + std::to_string(next_float++);
        if (shared_) shared_->push_back(entry);
    }
}

std::string LiteralPool::reference(const machine::LiteralPoolOperand& operand) const {
    const auto matches_operand = [&](const Entry& entry) { return matches(entry, operand); };
    const auto local = std::ranges::find_if(entries_, matches_operand);
    const auto& entry = local != entries_.end() ? *local : *std::ranges::find_if(*shared_, matches_operand);
    auto result = entry.label;
    if (operand.addend > 0) result += '+';
    if (operand.addend) result += std::to_string(operand.addend);
    return result;
}

bool LiteralPool::emit(std::ostream& out, ObjectFormat format, const CompilerOptions& options,
                       Diagnostics& diagnostics, bool followed_by_tables) const {
    if (entries_.empty() && !followed_by_tables) return true;
    std::string error;
    const auto section = function_data_section_directive(
        format, function_->symbol, split_section_,
        entity_->mergeable ? assembly_symbol(format, function_->symbol) : std::string{},
        error, options.group_sections.get());
    if (!section) {
        diagnostics.error(function_->location, error);
        return false;
    }
    out << *section << '\n';
    for (const auto& entry : entries_) {
        out << ".p2align " << std::countr_zero(alignment(entry.literal)) << '\n' << entry.label << ":\n";
        emit_literal(out, entry.literal);
    }
    return true;
}

} // namespace cross::native
