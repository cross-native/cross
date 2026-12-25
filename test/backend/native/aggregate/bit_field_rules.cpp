// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The C unit as part of the C++ program that runs the test.
#include "bit_field_rules.c"

extern "C" int CROSS_ENTRY();

int main() { return CROSS_ENTRY(); }
