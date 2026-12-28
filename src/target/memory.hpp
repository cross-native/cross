// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <initializer_list>
#include <string_view>

namespace cross {

// A minimum, independent of either linker segment alignment or the
// kernel's actual page size. Unknown systems get the MPU bound.
constexpr unsigned minimum_protection_unit(std::string_view triple) {
    for (const auto os : {"linux", "darwin", "apple", "windows", "mingw", "freebsd",
                          "netbsd", "openbsd", "dragonfly", "android"})
        if (triple.find(os) != std::string_view::npos) return 4096;
    return 32;
}

} // namespace cross
