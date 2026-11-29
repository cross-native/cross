// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 Count;
global volatile u32 seen;
global u32 scoped(in u32 arg) {
    seen = arg;
    volatile Count value = arg + 1u32;
    seen = value;
    {
        typedef u32 LocalCount;
        volatile LocalCount value = arg * 3u32;
        seen = value;
    }
    seen = value;
    return seen;
}
