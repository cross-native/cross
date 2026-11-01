// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <stdatomic.h>

extern _Atomic(unsigned long long) shared;
unsigned c_atomics(void) {
    if (atomic_load_explicit(&shared, memory_order_acquire) != 19) return 1;
    if (atomic_fetch_add_explicit(&shared, 20, memory_order_acq_rel) != 19) return 2;
    return 0;
}
