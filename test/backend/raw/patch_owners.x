// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef MIPS
#define RESULT "v0"
#define DONE register u32 link "ra"; $::_jr(link)
#define SCRATCH "t0", "t1"
#else
#define RESULT "rax"
#define DONE $::_ret()
#define SCRATCH "r10"
#endif

#ifdef EXPORTED
#define STORAGE global
#else
#define STORAGE static
#endif

[[raw_inline]] STORAGE u64 literal() {
#ifdef OPERAND
    u64 bits;
    $::_movabs(bits, $::patch(17u64));
    return bits;
#else
    return $::patch(17u64);
#endif
}

[[naked, clobber(SCRATCH)]] global u64 first() -> RESULT {
    register u64 result RESULT;
    result = literal();
    DONE;
}
#ifndef EXPORTED
[[naked, clobber(SCRATCH)]] global u64 second() -> RESULT {
    register u64 result RESULT;
    result = literal();
    DONE;
}
#endif
