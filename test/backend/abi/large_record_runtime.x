// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#if defined(TEST_AAPCS64)
#define RECORD_ABI "aapcs64"
#elif defined(TEST_WIN64)
#define RECORD_ABI "ms_abi"
#else
#define RECORD_ABI "sysv_abi"
#endif

struct Payload { u8 bytes[32771]; };
struct Aligned [[aligned(32768)]] { u64 number; };

static struct Payload source;
static struct Aligned aligned_source;
#if defined(TEST_AAPCS64)
static u32 [[atomic]] count;
#endif

[[abi(RECORD_ABI), noinline]] global struct Payload transfer(in struct Payload value) {
    value.bytes[0] ^= 71u8;
    value.bytes[16384] += 3u8;
    value.bytes[32770] += 17u8;
    return value;
}

[[abi(RECORD_ABI), noinline]] global struct Aligned increase(in struct Aligned value) {
    value.number += 3u64;
    return value;
}

#if defined(TEST_AAPCS64)
[[noinline]] static struct Payload choose(in struct Payload a, in struct Payload b, in u32 which) {
    u32 previous = 0;
    if (which)
        (void)$::atomic_compare_exchange(&count, &previous, 1u32,
                                         $::memory::relaxed, $::memory::relaxed);
    return which ? a : b;
}
#else
[[abi(RECORD_ABI), noinline]] global struct Payload mixed(in u32 delta "r10d",
                                                       in struct Payload value) {
    value.bytes[32770] += (u8)delta;
    return value;
}
#endif

global u32 test_main() {
    source.bytes[0] = 5u8;
    source.bytes[16384] = 68u8;
    source.bytes[32770] = 99u8;
    struct Payload result = transfer(source);
    if (source.bytes[0] != 5u8 || source.bytes[32770] != 99u8) return 1u32;
    if (result.bytes[0] != 66u8 || result.bytes[16384] != 71u8 ||
        result.bytes[32770] != 116u8) return 2u32;
#if defined(TEST_AAPCS64)
    struct Payload selected = choose(source, result, 0u32);
    if (selected.bytes[0] != 66u8 || selected.bytes[32770] != 116u8) return 4u32;
    selected = choose(source, result, 1u32);
    if (selected.bytes[0] != 5u8 || count != 1u32) return 5u32;
#else
    struct Payload selected = mixed(6u32, result);
    if (selected.bytes[0] != 66u8 || selected.bytes[32770] != 122u8) return 6u32;
#endif
    aligned_source.number = 27u64;
    struct Aligned result_aligned = increase(aligned_source);
    return result_aligned.number == 30u64 && aligned_source.number == 27u64 ? 0u32 : 3u32;
}
