// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 probe_sink = 0u32;

[[always_inline, link_name("mix_probe")]]
static u32 mix_probe(in u32 value) {
    if (value & 1u32) probe_sink += value;
    return value ^ 7u32;
}

[[noinline, runtime_only]]
global u32 record_probe(in u32 value) {
    probe_sink += value;
    return probe_sink;
}

global u32 probe_entry(in u32 value) {
    const u32 first = mix_probe(value); const u32 second = mix_probe(first);
    return record_probe(second);
}
