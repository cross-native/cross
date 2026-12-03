// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
struct triple { u64 a; u64 b; u64 c; };
// The record needs six integer result pieces. x32 has four such registers,
// so the result travels through the hidden pointer.
[[abi("x32")]] global struct triple too_many_results(in struct triple input) {
    return input;
}
