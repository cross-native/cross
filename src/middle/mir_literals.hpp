// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "common/uint128.hpp"

#include <cstdint>
#include <optional>

namespace cross::mir {

struct ParsedInteger {
    UInt128 value{};
    BuiltinType type{BuiltinType::I32};
};

struct ParsedFloating {
    std::uint64_t bits{};
    std::uint64_t bits_high{};
    BuiltinType type{BuiltinType::F64};
};

std::optional<ParsedFloating> parse_floating(const Expr& expression,
                                             unsigned address_bits);

unsigned builtin_bits(BuiltinType type, unsigned address_bits);

bool builtin_signed(BuiltinType type);

std::optional<ParsedInteger> patch_initial(const Expr& expression,
                                           unsigned address_bits);

} // namespace cross::mir
