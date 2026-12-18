// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global i32 ext(i32* w, i32 k);

global i32 chk(i32* w, i32 t) {
    if (t == 1) {
        w[4] = ext(w, 3) + w[5] * 9;
        return w[6];
    }
    if (t == 2 ||
        w[3] == t) {
        w[4] = ext(w, 5) + w[5] * 9;
        return w[6];
    }
    return w[7] * 3;
}
