// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>

#if WIN_ABI
#define FRAME_ABI __attribute__((ms_abi))
#else
#define FRAME_ABI
#endif

extern "C" {
extern volatile std::uint32_t frame_choice;
FRAME_ABI std::uint64_t frame_return();
FRAME_ABI std::uint64_t frame_value() { return 4; }
}

[[gnu::noinline]] std::uint64_t frame_driver(unsigned choice) {
    frame_choice = choice;
    auto result = frame_return();
    asm volatile("" : "+r"(result));
    return result;
}

int main() {
    return frame_driver(0) != 17 || frame_driver(1) != 14 || frame_driver(2) != 18;
}
