// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Channels { f32 low; f32 high; f32 drift; };

[[noinline]] global f32 join_channels(in struct Channels *dest,
                                      in const struct Channels *sample,
                                      in i32 replay) {
    struct Channels current;
    if (replay) {
        current = *sample;
    } else {
        current.low = sample->drift - sample->low;
        current.high = sample->high + sample->high;
        current.drift = sample->low + sample->high;
    }
    current.high += current.low;
    f32 score = current.low * current.high - current.drift;
    *dest = current;
    return score;
}

[[noinline]] global void sample_channels(in struct Channels *dest,
                                        in const struct Channels *sample) {
    dest->high = sample->low - sample->drift;
    dest->drift = sample->high * 4.0f32;
    dest->low = sample->drift + sample->high;
}

[[noinline]] global f32 call_channels(in struct Channels *dest,
                                      in const struct Channels *sample,
                                      in i32 replay) {
    struct Channels current;
    if (replay) current = *sample;
    else sample_channels(&current, sample);
    *dest = current;
    return current.high * current.drift + current.low;
}

struct Ledger { f32 weight; u32 serial; f64 balance; };

[[noinline]] global struct Ledger revise_ledger(in struct Ledger input,
                                                in const struct Ledger *cached,
                                                in i32 replay) {
    struct Ledger selected;
    if (replay) selected = *cached;
    else selected = input;
    selected.weight += 0.5f32;
    selected.serial ^= 0x936ac505u32;
    selected.balance -= (f64)selected.weight;
    return selected;
}

struct Encoded [[packed]] { u8 marker; f32 signal; f64 power; u8 trailer; };

[[noinline]] global f64 copy_encoded(in struct Encoded *dest,
                                     in const struct Encoded *input,
                                     in i32 replay) {
    struct Encoded local;
    if (replay) local = *input;
    else {
        local.marker = 0x93u8;
        local.signal = input->signal + 1.0f32;
        local.power = input->power * 2.0f64;
        local.trailer = 0xb7u8;
    }
    *dest = local;
    return local.power - (f64)local.signal;
}

typedef struct Channels ByteChannels [[aligned(1)]];
struct Frame { u8 head; ByteChannels value; u8 tail; };
$::static_assert($::offsetof(struct Frame, value) == 1uptr, "unaligned record");

[[noinline]] global f32 copy_frame_channels(in ByteChannels *dest,
                                           in const ByteChannels *input) {
    ByteChannels local = *input;
    local.low += local.drift;
    *dest = local;
    return local.low * local.high;
}

struct Levels { f32 a, b, c, d; };

[[noinline]] global struct Levels clear_levels(in i32 reset) {
    struct Levels levels;
    levels.a = 1.0f32;
    levels.b = 2.0f32;
    levels.c = 3.0f32;
    levels.d = 4.0f32;
    if (reset) $::memset(&levels, 0, sizeof(levels));
    return levels;
}

global i32 test_entry() {
    struct Channels seed = {2.0f32, 3.0f32, 6.0f32};
    struct Channels result;
    if (join_channels(&result, &seed, 1) != 4.0f32 ||
        result.low != 2.0f32 || result.high != 5.0f32 || result.drift != 6.0f32) return 1;
    if (join_channels(&result, &seed, 0) != 35.0f32 ||
        result.low != 4.0f32 || result.high != 10.0f32 || result.drift != 5.0f32) return 2;
    if (call_channels(&result, &seed, 1) != 20.0f32 ||
        result.low != 2.0f32 || result.high != 3.0f32 || result.drift != 6.0f32) return 3;
    if (call_channels(&result, &seed, 0) != -39.0f32 ||
        result.low != 9.0f32 || result.high != -4.0f32 || result.drift != 12.0f32) return 4;

    struct Ledger pending = {1.25f32, 0xfedc3210u32, 19.0f64};
    struct Ledger saved = {-1.0f32, 0x1004d307u32, 8.5f64};
    struct Ledger ledger = revise_ledger(pending, &saved, 0);
    if (ledger.weight != 1.75f32 || ledger.serial != 0x6db6f715u32 ||
        ledger.balance != 17.25f64) return 5;
    ledger = revise_ledger(pending, &saved, 1);
    if (ledger.weight != -0.5f32 || ledger.serial != 0x836e1602u32 ||
        ledger.balance != 9.0f64) return 6;

    struct Encoded code = {0xdeu8, 2.5f32, 13.0f64, 0x5au8};
    struct Encoded copy;
    if (copy_encoded(&copy, &code, 1) != 10.5f64 ||
        copy.marker != 0xdeu8 || copy.signal != 2.5f32 ||
        copy.power != 13.0f64 || copy.trailer != 0x5au8) return 7;
    if (copy_encoded(&copy, &code, 0) != 22.5f64 ||
        copy.marker != 0x93u8 || copy.signal != 3.5f32 ||
        copy.power != 26.0f64 || copy.trailer != 0xb7u8) return 8;

    struct Frame frame = {0xebu8, {2.0f32, -1.5f32, 4.0f32}, 0xd2u8};
    struct Frame destination = {0x04u8, {0.0f32, 0.0f32, 0.0f32}, 0xf1u8};
    if (copy_frame_channels(&destination.value, &frame.value) != -9.0f32 ||
        destination.value.low != 6.0f32 || destination.value.high != -1.5f32 ||
        destination.value.drift != 4.0f32 || destination.head != 0x04u8 ||
        destination.tail != 0xf1u8 || frame.head != 0xebu8 || frame.tail != 0xd2u8) return 9;

    struct Levels full = clear_levels(0);
    struct Levels empty = clear_levels(1);
    if (full.a != 1.0f32 || full.b != 2.0f32 ||
        full.c != 3.0f32 || full.d != 4.0f32) return 10;
    if (empty.a != 0.0f32 || empty.b != 0.0f32 ||
        empty.c != 0.0f32 || empty.d != 0.0f32) return 11;
    return 0;
}

global i32 test_main() { return test_entry(); }
