// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

extern "C" void CROSS_ENTRY(unsigned*);

int main() {
    CROSS_ENTRY(nullptr);
}
