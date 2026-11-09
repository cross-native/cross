// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef CHECK_DYNAMIC_RANGES
#define CHECK_DYNAMIC_RANGES 0
#endif
struct Parcel { i32 first; i32 second; };
static const u32 stripes[9] = { [1 ... 3] = 0x12345678u32, [5 ... 6] = 33, 44, [8] = 99 };
static const i32 inferred[] = { [2 ... 5] = 17, 23 };
static const struct Parcel parcels[4] = { [0 ... 2].second = 19, [3] = { 7, 11 } };
struct Concealed;
const struct Concealed distant_cell;
global const void *distant_location() { return &distant_cell; }
global void beacon() {}
static void *volatile beacon_location = (void *)(uptr)beacon;
static volatile uptr beacon_bits = (uptr)(void *)(uptr)beacon;
static void (*volatile beacon_call)() = (void (*)())(uptr)(void *)(uptr)beacon;
static i32 pebble = 73;
static void *volatile pebble_location = (void *)(uptr)&pebble;
static i32 tap(i32 *count) { *count += 1; return *count * 3; }
static struct Parcel new_parcel(i32 *count) { *count += 1; return (struct Parcel){ *count, *count + 8 }; }
static i32 evaluated_ranges() {
    i32 count = 0;
    i32 values[] = { [1 ... 4] = tap(&count), tap(&count) };
    return count * 100 + values[0] + values[1] + values[4] + values[5];
}
static i32 evaluated_record_ranges() {
    i32 count = 0;
    struct Parcel copies[3] = { [0 ... 2] = new_parcel(&count) };
    return count * 100 + copies[0].first + copies[1].second + copies[2].first;
}
struct Divided { u32 : 0; i32 lanes[3]; i32 tail; };
static const struct Divided divided = { .lanes[0 ... 1] = 61, 67 };
static const struct Parcel revised[4] = {
    [0 ... 2] = (struct Parcel){ 41, 43 }, [1].first = 47, [3] = { 53, 59 }
};
static i32 generic_range<uptr count>() {
    i32 values[] = { [1 ... count] = 13 };
    return (i32)sizeof(values) + values[count];
}
$::static_assert(evaluated_record_ranges() == 111, "record range evaluates once during translation");
$::static_assert(generic_range<3>() == 29, "range endpoints survive generic substitution");
$::static_assert(evaluated_ranges() == 212, "range values execute once during translation");
$::static_assert(sizeof(inferred) == 7 * sizeof(i32), "last endpoint infers the extent");
i32 private_seed;
static i32 private_seed = 37;
global i32 test_entry() {
    if (distant_location() != &distant_cell) return 12;
    if (stripes[0] != 0 || stripes[1] != 0x12345678u32 || stripes[3] != 0x12345678u32 ||
        stripes[4] != 0 || stripes[5] != 33 || stripes[6] != 33 || stripes[7] != 44 || stripes[8] != 99) return 1;
    if (inferred[0] != 0 || inferred[2] != 17 || inferred[5] != 17 || inferred[6] != 23) return 2;
    if (parcels[0].first != 0 || parcels[0].second != 19 || parcels[2].second != 19 || parcels[3].first != 7) return 3;
    if ((uptr)beacon_location != (uptr)beacon || beacon_bits != (uptr)beacon ||
        (uptr)pebble_location != (uptr)&pebble || private_seed != 37) return 4;
    beacon_call();
    i32 count = 0;
    i32 values[7] = { [1 ... 4] = tap(&count), tap(&count) };
    if (count != 2 || values[0] != 0 || values[1] != 3 || values[4] != 3 || values[5] != 6 || values[6] != 0) return 5;
    i32 tiles[3][4] = { [0 ... 1][1 ... 2] = tap(&count), [2][3] = tap(&count) };
    if (count != 4 || tiles[0][0] != 0 || tiles[0][1] != 9 || tiles[1][2] != 9 || tiles[2][3] != 12) return 6;
    struct Parcel boxes[4] = { [0 ... 2] = { tap(&count), tap(&count) }, [3].second = tap(&count) };
    if (count != 7 || boxes[0].first != 15 || boxes[2].first != 15 || boxes[2].second != 18 || boxes[3].second != 21) return 7;
    struct Parcel copies[3] = { [0 ... 2] = new_parcel(&count) };
    if (count != 8 || copies[0].first != 8 || copies[1].second != 16 || copies[2].first != 8) return 8;
    i32 local_extent[] = { [1 ... sizeof(count)] = 29 };
    if (sizeof(local_extent) != 5 * sizeof(i32) || local_extent[4] != 29) return 9;
    [[section(".rodata.local.keys")]] static const i32 local_keys[5] = { [1 ... 3] = 31, 43 };
    if (local_keys[0] != 0 || local_keys[3] != 31 || local_keys[4] != 43) return 10;

#if CHECK_DYNAMIC_RANGES
    i32 length = 6;
    i32 dynamic[length] = { [1 ... 3] = tap(&count) };
    if (count != 9 || dynamic[0] != 0 || dynamic[1] != 27 || dynamic[3] != 27 || dynamic[5] != 0) return 13;

#endif
    struct Parcel revised_local[3] = { [0 ... 2] = new_parcel(&count), [1].first = 71 };
    if (revised_local[0].first != count || revised_local[1].first != 71 ||
        revised_local[2].second != count + 8) return 15;
    if (divided.lanes[0] != 61 || divided.lanes[1] != 61 || divided.lanes[2] != 0 || divided.tail != 67) return 17;
    if (revised[0].first != 41 || revised[1].first != 47 || revised[2].second != 43 || revised[3].first != 53) return 16;
    if (generic_range<3>() != 29 || evaluated_record_ranges() != 111) return 14;
    return evaluated_ranges() == 212 ? 0 : 11;
}
global u32 test_main() { return (u32)test_entry(); }
