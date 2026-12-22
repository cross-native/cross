// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/instructions.hpp"

#include "target/target.hpp"

#include <charconv>

namespace cross::powerpc {
namespace {

std::optional<std::int64_t> number(std::string_view text) {
    std::int64_t value{};
    const auto* end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != end) return std::nullopt;
    return value;
}

} // namespace

std::optional<OperandType> operand_type(std::string_view name) {
    using Id = OperandTypeId;
    const auto typed = [](OperandType type, Id id) {
        type.id = static_cast<std::uint16_t>(id);
        return type;
    };
    const auto reg = [&](Id id, std::string_view register_class, std::int64_t last, unsigned bits,
                         std::string_view feature = {}) {
        OperandType type{OperandKind::Register, register_class, 0, last};
        type.exposable = bits != 0;
        if (bits != 0) type.widths = {{bits}};
        if (!feature.empty()) type.required_features = {feature};
        return typed(type, id);
    };
    if (name == "gpr") return reg(Id::Gpr, "integer", 31, 32);
    if (name == "base") return reg(Id::Base, "integer", 31, 0);
    if (name == "fpr") return reg(Id::Fpr, "floating", 31, 0, "hard-float");
    if (name == "ps") return reg(Id::Paired, "floating", 31, 0, "paired");
    if (name == "crf") return reg(Id::ConditionField, "condition", 7, 0);
    const auto immediate = [&](Id id, std::int64_t low, std::int64_t high, unsigned relocated = 0) {
        OperandType type{OperandKind::Immediate, {}, low, high};
        type.relocated_bits = relocated;
        type.exposable = id == Id::Immediate || relocated != 0;
        return typed(type, id);
    };
    if (name == "crb") return immediate(Id::ConditionBit, 0, 31);
    if (name == "simm16") return immediate(Id::Signed16, -32768, 32767, 16);
    if (name == "simm16_high") return immediate(Id::SignedHigh16, 0, 65535, 16);
    if (name == "uimm16") return immediate(Id::Unsigned16, 0, 65535, 16);
    if (name == "byte_count") return immediate(Id::ByteCount, 1, 32);
    const auto memory = [&](Id id, unsigned bits) {
        OperandType type{OperandKind::Memory, "integer", 0, 31, bits == 16 ? 16U : 0U,
                         -(std::int64_t{1} << (bits - 1)), (std::int64_t{1} << (bits - 1)) - 1};
        return typed(type, id);
    };
    if (name == "mem16") return memory(Id::Memory16, 16);
    if (name == "mem16_update") return memory(Id::Memory16Update, 16);
    if (name == "mem12") return memory(Id::Memory12, 12);
    if (name == "mem12_update") return memory(Id::Memory12Update, 12);
    // Targets count words, in the bits below the two that every
    // instruction address has clear.
    const auto target = [&](Id id, unsigned bits) {
        OperandType type{OperandKind::Label, {}, -(std::int64_t{1} << (bits - 1)), (std::int64_t{1} << (bits - 1)) - 1};
        type.relocated_bits = bits;
        type.relocated_slices = {{2, bits, 0}};
        return typed(type, id);
    };
    if (name == "branch26") return target(Id::Branch26, 24);
    if (name == "branch16") return target(Id::Branch16, 14);
    if (name == "absolute26") return target(Id::Absolute26, 24);
    if (name == "absolute16") return target(Id::Absolute16, 14);
    // uimmN, simmN, and LOW..HIGH.
    if (const auto dots = name.find(".."); dots != std::string_view::npos) {
        const auto low = number(name.substr(0, dots));
        const auto high = number(name.substr(dots + 2));
        if (!low || !high || *low > *high) return std::nullopt;
        return immediate(Id::Immediate, *low, *high);
    }
    const bool is_signed = name.starts_with("simm");
    if (!is_signed && !name.starts_with("uimm")) return std::nullopt;
    const auto bits = number(name.substr(4));
    if (!bits || *bits < 1 || *bits > 32) return std::nullopt;
    if (is_signed) return immediate(Id::Immediate, -(std::int64_t{1} << (*bits - 1)), (std::int64_t{1} << (*bits - 1)) - 1);
    return immediate(Id::Immediate, 0, (std::int64_t{1} << *bits) - 1);
}

} // namespace cross::powerpc
