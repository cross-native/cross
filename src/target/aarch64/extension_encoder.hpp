// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "assembler/assembler.hpp"

#include <functional>

namespace cross::aarch64 {

struct MovprfxUse {
    unsigned destination;
    int predicate;
    unsigned element;
    bool prefix;
    bool independent_source;
};

struct ExtensionEncoding {
    std::uint32_t word{};
    std::optional<assembler::ExpressionId> pc_target;
    std::optional<MovprfxUse> movprfx;
};

bool has_extension_mnemonic(std::string_view mnemonic);

// Empty if no extension form matches. A matching disabled form reports its
// feature requirement. A PC target needs the backwards PAuth word fixup.
std::optional<ExtensionEncoding> encode_extension(
    assembler::Assembler& as, std::string_view mnemonic, assembler::Cursor cursor,
    const std::function<bool(std::string_view)>& enabled,
    const std::function<std::optional<unsigned>(std::string_view, std::string_view)>& lookup);

} // namespace cross::aarch64
