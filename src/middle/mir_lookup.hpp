// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/data_ir.hpp"

namespace cross::mir::detail {

// Both switch conversion and linear recurrences synthesize private
// integer arrays. Keep the type, alignment and target byte order together.
inline hir::ObjectId integer_table(hir::Module& hir, data::Module& data,
                                   const hir::Function& owner, SourceLocation location,
                                   std::string symbol, unsigned width,
                                   std::span<const std::uint64_t> entries) {
    const auto element = *hir.builtin(width == 8 ? BuiltinType::U8 :
                                      width == 16 ? BuiltinType::U16 :
                                      width == 32 ? BuiltinType::U32 : BuiltinType::U64);
    const auto count = static_cast<unsigned>(entries.size());
    const auto type = hir.array_of(element, count);
    const auto bytes = width / 8;
    const hir::ObjectId id{static_cast<std::uint32_t>(hir.objects.size())};
    hir::Object entity{};
    entity.id = id;
    entity.location = location;
    entity.source_unit = owner.source_unit;
    entity.unit_index = owner.unit_index;
    entity.link_symbol = std::move(symbol);
    entity.linkage = Linkage::Static;
    entity.type = type;
    entity.minimum_alignment = bytes;
    entity.literal = true;
    data::Object image{};
    image.source = id;
    image.location = location;
    image.type = type;
    image.initializer = data::InitializerKind::Aggregate;
    image.alignment = bytes;
    image.size = count * bytes;
    image.read_only = image.invariant = true;
    image.bytes.reserve(image.size);
    for (auto entry : entries)
        for (unsigned j = 0; j < bytes; ++j) {
            const auto shift = data.byte_order == ByteOrder::Little ? j : bytes - 1U - j;
            image.bytes.push_back(static_cast<unsigned char>(entry >> (8 * shift)));
        }
    hir.objects.push_back(std::move(entity));
    data.object_indices.emplace(id.value, data.objects.size());
    data.objects.push_back(std::move(image));
    return id;
}

} // namespace cross::mir::detail
