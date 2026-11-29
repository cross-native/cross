// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../support/replace_patch.hpp"

extern "C" {
extern std::uintptr_t copied_field;
int raw_patch_entry();
}

int main() {
    if (!replace_patch(copied_field, UINT64_C(7), UINT64_C(0xabcdef0087654321))) return 90;
    return raw_patch_entry();
}
