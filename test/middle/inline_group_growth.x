// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 expand(in u32 value) {
    value ^= value >> 9u32;
    value ^= value << 7u32;
    return value ^ (value >> 5u32);
}

global u32 earlier(in u32 value) {
    return expand(value) + 1u32;
}

global u32 later(in u32 value) {
    return expand(value) - 1u32;
}

[[always_inline]] global u32 required_expand(in u32 value) {
    value ^= value >> 7u32;
    value ^= value << 9u32;
    return value ^ (value >> 3u32);
}

global u32 required_user(in u32 value) {
    return required_expand(value) - 1u32;
}

[[link_name("private_expand")]]
static u32 private_expand(in u32 value) {
    value ^= value >> 3u32;
    value ^= value << 5u32;
    return value ^ (value >> 7u32);
}

global u32 private_user(in u32 value) {
    return private_expand(value) - 1u32;
}
