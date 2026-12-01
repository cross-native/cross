// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <csignal>
#include <cstdint>
#include <cstdlib>

extern "C" {
std::uint32_t CROSS_ENTRY();
extern volatile std::sig_atomic_t bounds_trace, expected_trace;
}
static_assert(sizeof(std::sig_atomic_t) == sizeof(std::uint32_t));

void trapped(int) {
    std::_Exit(expected_trace != 0 && bounds_trace == expected_trace ? 0 : 1);
}

int main() {
    std::signal(SIGILL, trapped);
    const auto status = CROSS_ENTRY();
    return expected_trace == 0 && status == 0 ? 0 : 1;
}
