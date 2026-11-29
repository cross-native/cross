// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../support/replace_patch.hpp"
#include <cstdio>
#include <initializer_list>

extern "C" {
extern std::uintptr_t patch_copy_sink;
extern std::uintptr_t patch_branch_sink;
extern std::uintptr_t patch_loop_sink;
extern std::uintptr_t patch_index_sinks[2][2];
extern std::uint32_t patch_expected;
std::uint32_t syntax_raw_entry();
}

int main() {
    // Obey Cross's immutable patch protocol: patch all fields before any
    // execution of their containing functions, using an independent host writer.
    for (const auto sink : {patch_copy_sink, patch_branch_sink, patch_loop_sink, patch_index_sinks[1][1]}) {
        if (!replace_patch(sink, 7u, 23u)) {
            std::fputs("could not rewrite the original patch cell\n", stderr);
            return 1;
        }
    }
    patch_expected = 23;
    return static_cast<int>(syntax_raw_entry());
}
