// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/link.hpp"

#include <algorithm>

namespace cross::linker {
namespace {

using Bytes = std::vector<std::uint8_t>;
using Properties = std::map<std::uint32_t, Bytes>;

std::uint64_t number(const Bytes& data, std::size_t at, unsigned width) {
    std::uint64_t result = 0;
    for (unsigned i = 0; i < width; ++i) result |= std::uint64_t{data[at + i]} << (8 * i);
    return result;
}

void append32(Bytes& data, std::size_t value) {
    for (unsigned i = 0; i < 4; ++i) data.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}

enum class Merge { And, Or, OrIfPresent, Maximum, Equal };

Merge rule(std::uint32_t type, bool x86) {
    if (type == 1) return Merge::Maximum; // GNU_PROPERTY_STACK_SIZE
    if (type >= 0xb0000000 && type < 0xb0008000) return Merge::And;
    if (type >= 0xb0008000 && type < 0xb0010000) return Merge::Or;
    if (!x86 && type == 0xc0000000) return Merge::And;
    if (x86 && type >= 0xc0000000 && type < 0xc0008000) return Merge::And;
    if (x86 && type >= 0xc0008000 && type < 0xc0010000) return Merge::Or;
    if (x86 && type >= 0xc0010000 && type < 0xc0018000) return Merge::OrIfPresent;
    return Merge::Equal;
}

bool combine_property(Bytes& left, const Bytes& right, Merge op) {
    if (op == Merge::Equal) return left == right;
    if (op == Merge::Maximum) {
        if (number(left, 0, 8) < number(right, 0, 8)) left = right;
    } else {
        for (unsigned i = 0; i < 4; ++i) {
            if (op == Merge::And) left[i] &= right[i];
            else left[i] |= right[i];
        }
    }
    return true;
}

bool parse(const Bytes& data, bool x86, Properties& file) {
    std::size_t at = 0;
    while (at < data.size()) {
        if (data.size() - at < 16 || number(data, at, 4) != 4 || number(data, at + 8, 4) != 5 ||
            number(data, at + 12, 4) != 0x00554e47) return false;
        const auto length = number(data, at + 4, 4);
        at += 16;
        if (length > data.size() - at || length % 8) return false;
        const auto end = at + length;
        while (at < end) {
            const auto type = static_cast<std::uint32_t>(number(data, at, 4));
            const auto size = number(data, at + 4, 4);
            const auto padded = (size + 7) & ~std::uint64_t{7};
            at += 8;
            const auto op = rule(type, x86);
            if (padded > end - at || (op == Merge::Maximum && size != 8) ||
                (op != Merge::Equal && op != Merge::Maximum && size != 4)) return false;
            Bytes value(data.data() + at, data.data() + at + size);
            auto [it, first] = file.try_emplace(type, value);
            if (!first && !combine_property(it->second, value, op == Merge::And ? Merge::Or : op)) return false;
            at += padded;
        }
    }
    return true;
}

} // namespace

void Link::merge_properties() {
    const bool x86 = object_.machine == 62;
    if (!x86 && object_.machine != 183) return;
    Properties merged;
    std::map<std::uint32_t, std::size_t> present;
    std::size_t objects = 0;
    for (const auto& file : files_) {
        if (file->raw || file->just_symbols) continue;
        ++objects;
        Properties properties;
        for (const auto& section : file->sections) {
            if (!section || !section->included() || section->type != elf::sht_note ||
                section->name != ".note.gnu.property") continue;
            if (!parse(section->data, x86, properties)) {
                diagnostics_.command_error(section->location(0) + ": invalid GNU property note");
                return;
            }
            if (!property_) property_ = section.get();
            else section->discarded = true;
        }
        for (const auto& [type, value] : properties) {
            ++present[type];
            auto [it, first] = merged.try_emplace(type, value);
            if (!first && !combine_property(it->second, value, rule(type, x86))) {
                diagnostics_.command_error(file->name() + ": incompatible GNU property " + std::to_string(type));
                return;
            }
        }
    }
    if (!property_) return;
    Bytes descriptor;
    for (const auto& [type, value] : merged) {
        const auto op = rule(type, x86);
        if ((op == Merge::And || op == Merge::OrIfPresent) && present[type] != objects) continue;
        if ((op == Merge::And || op == Merge::Or) && number(value, 0, 4) == 0) continue;
        append32(descriptor, type);
        append32(descriptor, value.size());
        descriptor.insert(descriptor.end(), value.begin(), value.end());
        descriptor.resize((descriptor.size() + 7) & ~std::size_t{7});
        if (type == (x86 ? 0xc0000002U : 0xc0000000U)) feature_bits_ = static_cast<std::uint32_t>(number(value, 0, 4));
    }
    if (descriptor.empty()) {
        property_->discarded = true;
        return;
    }
    auto& data = property_->data;
    data.clear();
    append32(data, 4);
    append32(data, descriptor.size());
    append32(data, 5);
    append32(data, 0x00554e47);
    data.insert(data.end(), descriptor.begin(), descriptor.end());
    property_->size = data.size();
    property_->alignment = 8;
    property_->keep = true;
}

} // namespace cross::linker
