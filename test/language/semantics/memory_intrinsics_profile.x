// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global void profiled_copy(in void *to, in const void *from, in uptr count, in bool rare) {
    if (rare) {
        $::memcpy(to, from, count);
    } else {
        $::memcpy(to, from, 64);
    }
}

global void unsampled_copy(in void *to, in const void *from, in uptr count) {
    $::memcpy(to, from, count);
}

[[cold]] [[noinline]] global void attributed_copy(in u64 *to, in const u64 *from) {
    $::memcpy(to, from, 128);
}
