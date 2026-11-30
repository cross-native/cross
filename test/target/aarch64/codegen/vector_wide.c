/* Copyright (C) 2026 Cross contributors
   SPDX-License-Identifier: GPL-3.0-or-later */
typedef float floats __attribute__((vector_size(32)));
extern floats transform(floats x);
floats c_shift(floats x) { return x + (floats){1,2,3,4,5,6,7,8}; }
int c_check(void) {
    floats x = {1,2,3,4,5,6,7,8};
    floats r = transform(x);
    for (unsigned i = 0; i < 8; ++i) if (r[i] != 2 * x[i] + 1) return 7;
    return 0;
}
