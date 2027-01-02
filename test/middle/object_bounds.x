// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// -fobject-bounds-trap checks accesses through pointers whose object the
// optimizer knows. objects_ok stays inside, and every other entry traps.

struct node { u32 value; u16 number; u8 next, flags; };
global u32 bits[4] = {1u32, 2u32, 3u32, 4u32};
global struct node nodes[8];
struct pair { u32 first[3]; u32 second[5]; };
global struct pair both;
[[weak]] global u32 shared[2] = {5u32, 6u32};

// A table that an inlined function gets as a pointer.
[[always_inline]] static void release(u32 *table, i32 slot) { table[slot >> 5] &= ~(1u32 << (slot & 31)); }
[[always_inline]] static u32 get(const u32 *table, i32 index) { return table[index]; }
[[noinline]] global void release_bit(in u8 slot) { release(bits, slot); }
[[noinline]] global void release_proved(in u8 slot) { release(bits, slot & 127); }
[[noinline]] global u32 second_checked(in i32 index) { return get(&both.second[1], index); }
[[noinline]] global u32 local_checked(in i32 index, in u32 value) {
    u32 table[4] = {1u32, value, 3u32, value};
    return get(table, index);
}
[[noinline]] global u32 weak_unknown(in i32 index) { const u32 *at = shared; return at[index]; }
[[noinline]] global u32 pointer_unknown(in const u32 *table, in i32 index) { return get(table, index); }
[[no_sanitize("bounds"), noinline]] global u32 exempt_unknown(in i32 index) { const u32 *at = bits; return at[index]; }

// Pointers that walk: one test for all members of a record.
[[noinline]] global void walk_checked(in u32 count) {
    for (struct node *at = nodes; count != 0u32; ++at, --count) {
        at->value = count;
        at->number = 3u16;
        at->next = 1u8;
        at->flags = 2u8;
    }
}
[[noinline]] global void early_checked(in u32 count) {
    for (struct node *at = nodes - 1; count != 0u32; --count) (++at)->value = count;
}
[[noinline]] global void back_checked(in u32 count) {
    for (struct node *at = nodes + 8; count != 0u32; --count) (--at)->flags = 7u8;
}

// Copies of fixed and of variable sizes.
[[noinline]] global void clear_checked(in uptr bytes) { $::memset(&bits[1], 0, bytes); }
[[noinline]] global void clear_from(in i32 index, in uptr bytes) { u32 *at = bits; $::memset(at + index, 0, bytes); }
[[noinline]] global void copy_proved(in const u32 *from) { $::memcpy(&bits[1], from, 12uptr); }
[[noinline]] global void copy_refused(in const u32 *from) { u32 *at = bits; $::memcpy(at + 1, from, 16uptr); }

// The compiler's own accesses to the state of a variable argument list.
[[noinline]] static i32 summed(void *list, i32 count) {
    i32 sum = 0;
    while (count-- > 0) sum += $::variadic_next(list, i32);
    return sum;
}
[[noinline, variadic(void *list "va_list")]] global i32 listed(i32 count, ...) { return summed(list, count); }

global u32 objects_ok() {
    release_bit(127u8);
    release_proved(255u8);
    if (bits[3] != 4u32) return 1u32;
    both.first[2] = 7u32;
    both.second[4] = 9u32;
    // The whole object is the bound.
    if (second_checked(-2i32) != 7u32 || second_checked(3i32) != 9u32) return 2u32;
    if (local_checked(3i32, 5u32) != 5u32) return 3u32;
    if (weak_unknown(1i32) != 6u32) return 4u32;
    if (pointer_unknown(bits, 1i32) != 2u32 || exempt_unknown(0i32) != 1u32) return 5u32;
    walk_checked(8u32);
    if (nodes[7].value != 1u32 || nodes[0].flags != 2u8) return 6u32;
    early_checked(8u32);
    back_checked(8u32);
    if (nodes[0].flags != 7u8 || nodes[7].flags != 7u8) return 7u32;
    const u32 from[3] = {6u32, 7u32, 8u32};
    copy_proved(from);
    if (bits[3] != 8u32) return 8u32;
    clear_checked(12uptr);
    clear_from(0i32, 16uptr);
    clear_from(4i32, 0uptr);
    if (listed(9, 1, 2, 3, 4, 5, 6, 7, 8, 9) != 45) return 9u32;
    return bits[0] | bits[3];
}
global u32 objects_bit() { release_bit(128u8); return 0u32; }
global u32 objects_second() { return second_checked(4i32); }
global u32 objects_before() { return second_checked(-5i32); }
global u32 objects_local() { return local_checked(4i32, 1u32); }
global u32 objects_walk() { walk_checked(9u32); return 0u32; }
global u32 objects_back() { back_checked(9u32); return 0u32; }
global u32 objects_clear() { clear_checked(13uptr); return 0u32; }
global u32 objects_from() { clear_from(2i32, 9uptr); return 0u32; }
global u32 objects_index() { clear_from(-1i32, 4uptr); return 0u32; }
global u32 objects_copy() { copy_refused(bits); return 0u32; }

#if defined(CASE)
global u32 test_entry() { return CASE(); }
#else
global i32 test_main() { return (i32)objects_ok(); }
global i32 test_entry() { return test_main(); }
#endif
