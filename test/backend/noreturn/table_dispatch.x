// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global void sink(u32 value);

static u32 decode(u32 selector) {
    switch (selector) {
    case 3: return 19;
    case 4: return 73;
    case 5: return 51;
    case 6: return 36;
    case 7: return 2;
    case 8: return 120;
    case 9: return 13;
    case 10: return 44;
    default: return 26;
    }
}

global void never(u32 prefix, u32 unused1, u32 unused2, u32 unused3, u32 key) {
    u32 payload = prefix ^ decode(key & 15);
    for (;;) sink(payload);
}
