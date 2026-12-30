// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 top_cell;
global u32 conditional_cell;
global u32 exit_cell;
global u32 pair_cell;
global u32 write_cell;
global u32 read_cell;
global u32 clear_cell;
global u32 recurrence_cell;
global u32 mixed_cell;
global u32 type_cell;
global u32 values[8];
global f32 floats[8];
global volatile u32 volatile_cell;
global u32 rotated_cell;

// The locations behind pointers lie at the offset 52, but `last` at 56.
struct totals { u32 parts[13]; u32 sum; u32 last; };
global struct totals shared;
global u32 [[atomic]] atomic_cell;

[[noinline]] global void top_tested(in u32 n) {
    for (u32 i = 0u32; i < n; ++i) top_cell = i * 7u32 + 2u32;
}

[[noinline]] global void conditional(in u32 n, in u32 mask) {
    u32 i = 0u32;
    do {
        u32 old = conditional_cell;
        if ((i & mask) != 0u32) conditional_cell = old * 5u32 + i;
        ++i;
    } while (i < n);
}

[[noinline]] static u32 read_index(in u32 *p) { return *p; }

[[noinline]] global u32 minimum_index(in u32 *p, in u32 n) {
    u32 index[1];
    index[0] = 0u32;
    u32 minimum = p[0];
    for (u32 i = 1u32; i < n; ++i) {
        u32 value = p[i];
        if (value < minimum) {
            minimum = value;
            index[0] = i;
        }
    }
    return read_index(index);
}

[[noinline]] global u32 exit_pair(in u32 n, in u32 mask) {
    u32 i = 0u32;
    u32 sum = 0u32;
    do {
        u32 value = exit_cell;
        sum = sum + value;
        if ((i & mask) != 0u32) exit_cell = value * 3u32 + i;
        ++i;
    } while (i < n);
    return sum + exit_cell;
}

[[noinline]] global void pair(in u32 n) {
    for (u32 i = 0u32; i < n; ++i) pair_cell = pair_cell * 3u32 + i;
}

[[noinline]] static u32 write_in_call(in u32 i) {
    write_cell = write_cell + 9u32;
    return i ^ 3u32;
}

[[noinline]] static u32 read_in_call(in u32 i) {
    return read_cell ^ i;
}

[[noinline]] static u32 clear_call(in u32 i) {
    return (i * 33u32) ^ values[i & 7u32];
}

[[noinline]] global void calls_write(in u32 n) {
    for (u32 i = 0u32; i < n; ++i) {
        u32 k = write_in_call(i);
        write_cell = write_cell + k;
    }
}

[[noinline]] global void calls_read(in u32 n) {
    for (u32 i = 0u32; i < n; ++i) read_cell = read_cell + read_in_call(i);
}

[[noinline]] global void calls_clear(in u32 n) {
    for (u32 i = 0u32; i < n; ++i) {
        u32 k = clear_cell;
        clear_cell = k + clear_call(i);
    }
}

[[noinline]] global void effectful(in u32 n) {
    for (u32 i = 0u32; i < n; ++i) {
        volatile_cell = volatile_cell + i;
        atomic_cell = atomic_cell + i;
    }
}

[[noinline]] global void recurrence(in u32 n) {
    u32 *p = values;
    for (u32 i = 0u32; i < n; ++i) {
        recurrence_cell = recurrence_cell + *p;
        p = p + 1;
    }
}

[[noinline]] global void mixed_recurrence(in u32 n, in bool mix) {
    u32 *p = values;
    for (u32 i = 0u32; i < n; ++i) {
        mixed_cell = mixed_cell + *p;
        if (mix && i == 0u32) p = &mixed_cell;
        else p = p + 1;
    }
}

[[noinline]] global f32 typed_load(in u32 n, in f32 *p) {
    f32 result = 0.0f32;
    for (u32 i = 0u32; i < n; ++i) {
        type_cell = type_cell + i;
        result = result + p[i];
    }
    return result;
}

[[noinline]] global void rotated(in u32 n) {
    for (u32 i = 0u32; i < n; ++i) rotated_cell += i * 7u32;
}

// The first pass accesses the location, so the entry load is as valid.
[[noinline]] global void pointer_sum(in struct totals *p, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) p->sum += i * i;
}

[[noinline]] global void pointer_parts(in struct totals *p, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) {
        p->parts[i & 7u32] = i;
        p->sum += i * i;
    }
}

[[noinline]] global void pointer_both(in struct totals *p, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) {
        p->sum += i;
        p->last += i * i;
    }
}

[[noinline]] global void pointer_last(in struct totals *p, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) {
        p->parts[i & 7u32] = i;
        p->last = i * 3u32;
    }
}

// Its store stays: at the exit it would need a test.
[[noinline]] global void pointer_some(in struct totals *p, in u32 n, in u32 mask) {
    for (u32 i = 0u32; i < n; ++i) {
        u32 old = p->sum;
        if ((i & mask) != 0u32) p->sum = old * 5u32 + i;
    }
}

[[noinline]] global void pointer_index(in u32 *p, in u32 k, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) p[k + 13u32] += i * i;
}

// No pass has to access the location.
[[noinline]] global void pointer_rare(in struct totals *p, in u32 n, in u32 mask) {
    for (u32 i = 0u32; i < n; ++i)
        if ((i & mask) != 0u32) p->sum += i;
}

// The elements or the callee may read the location, or the next pass has
// another one.
[[noinline]] global void pointer_alias(in u32 *p, in const u32 *q, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) p[13] += q[i];
}

[[noinline]] static u32 read_shared(in u32 i) { return shared.sum ^ i; }

[[noinline]] global void pointer_call(in struct totals *p, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) p->sum += read_shared(i);
}

[[noinline]] global void pointer_moves(in struct totals *p, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) {
        p->sum += i;
        p += p->last;
    }
}

// Both words must be in the home when the helper reads the record.
struct observed_pair { u32 sum; u32 salt; };

[[noinline]] static u32 finish_pair(in const struct observed_pair *p) {
    return p->sum ^ p->salt;
}

[[noinline]] global u32 final_record(in u32 n, in const u32 *p) {
    struct observed_pair state;
    state.salt = 7u32;
    state.sum = 2u32;
    for (u32 i = 0u32; i < n; ++i)
        state.sum = state.sum * 3u32 + p[i];
    return finish_pair(&state);
}

// The helper sometimes leaves the input unchanged. Both the write
// before the call and the reload afterwards matter.
[[noinline]] static void adjust(in u32 *v, in u32 mask) {
    if (mask & 1u32) *v += mask;
}

[[noinline]] global u32 borrowed_word(in u32 n, in u32 mask) {
    u32 word = 3u32;
    u32 i = 0u32;
    do {
        if (word > 0x7fffffffu32) return word;
        word = 3u32 * word + i;
        if (i == 2u32) [[unlikely]] adjust(&word, mask);
        ++i;
    } while (i < n);
    return word;
}

// A cold update in the loop and a last read after it both need
// the latest sum. Only the first call can change it.
[[noinline]] static void update_pair(in struct observed_pair *state) {
    state->sum += state->salt;
    state->salt++;
}

[[noinline]] global u32 cold_observer(in u32 n, in u32 mask) {
    struct observed_pair state;
    state.sum = 0u32;
    state.salt = 2u32;
    u32 i = 0u32;
    do {
        state.sum += i;
        if ((i & mask) == 0u32) [[unlikely]] update_pair(&state);
        ++i;
    } while (i < n);
    return finish_pair(&state);
}

// All three calls borrow the record. Only the middle one can change
// the sum, and that write can be skipped. An indexed access to the tail
// must still meet a constant access to the same element.
struct borrowed_state { u32 sum; u32 salt; u32 tail[2]; };

[[noinline]] static void change_salt(in struct borrowed_state *s) {
    s->salt += 4u32;
}

[[noinline]] static u32 last_sum(in const struct borrowed_state *s) {
    return s->sum;
}

[[noinline]] global u32 borrowed_tail(in u32 n, in u32 mask) {
    struct borrowed_state s;
    s.sum = 1u32;
    s.salt = 5u32;
    s.tail[0] = 1u32;
    s.tail[1] = 2u32;
    for (u32 i = 0u32; i < n; ++i) {
        s.sum += i;
        s.tail[0] += 3u32;
        s.tail[i & 1u32] += s.sum;
        if (i == 1u32) [[unlikely]] change_salt(&s);
        if (i == 2u32) [[unlikely]] adjust(&s.sum, mask);
    }
    return last_sum(&s) + s.salt + s.tail[0] + s.tail[1];
}

// The call on every trip only updates salt. Spilling the sum before
// that call and reloading it afterwards would cost as much as the loop.
[[noinline]] global u32 separate_fields(in u32 n) {
    struct borrowed_state s;
    s.sum = 1u32;
    s.salt = 5u32;
    for (u32 i = 0u32; i < n; ++i) {
        s.sum += i;
        change_salt(&s);
    }
    return last_sum(&s) + s.salt;
}

// A whole initializer supplies the old value if the callee skips its
// write. A conditional store and a store of just one byte cannot be
// treated as a new definition of the word.
struct seeded { u32 sum; u32 salt; u32 lane[4]; };

[[noinline]] static void seed_word(in u32 *p, in u32 n) { *p = n; }
[[noinline]] static void maybe_seed(in u32 *p, in u32 n) {
    if (n) *p = n;
}
[[noinline]] static void replace_byte(in u8 *p) { *p = 0u8; }
[[noinline]] static u32 read_seed(in const struct seeded *p) { return p->sum + p->salt; }

[[noinline]] global u32 seeded_fields(in u32 n, in u32 first) {
    struct seeded s = { 0u32, 7u32, { 1u32, 1u32, 1u32, 1u32 } };
    seed_word(&s.sum, first);
    maybe_seed(&s.salt, n);
    for (u32 i = 0; i < n; ++i) {
        s.sum += i;
        s.lane[(i + (first ^ 3u32)) & 3u32] += s.sum;
    }
    return read_seed(&s) + s.lane[1];
}

[[noinline]] global u32 partial_seed(in u32 n) {
    struct seeded s = { 0xffffffffu32, 7u32, { 1u32, 1u32, 1u32, 1u32 } };
    replace_byte((u8*)&s.sum);
    for (u32 i = 0; i < n; ++i) s.sum -= 1u32;
    return read_seed(&s);
}

// The same whole assignment reaches the loop on either edge.
[[noinline]] global u32 initial_fields(in u32 n, in u32 one) {
    struct seeded s = { 0 };
    if (one) s = (struct seeded){ 5, 2, { 0 } };
    for (u32 i = 0; i < n; ++i) s.sum += 3u32;
    return read_seed(&s);
}

// The zero spans two words. A later whole overwrite must also
// replace the loop value, even in the middle of a trip.
struct seed_pair { u32 sum; u32 salt; };
[[noinline]] static u32 pair_sum(in const struct seed_pair *p) { return p->sum + p->salt; }

[[noinline]] global u32 whole_pair(in u32 n, in u32 replace) {
    struct seed_pair p = { 0 };
    for (u32 i = 0; i < n; ++i) {
        p.sum += i;
        if (i == replace) p = (struct seed_pair){ 5, 2 };
    }
    return pair_sum(&p);
}

// Reads through const pointers have the same value, but the
// assignment to the second word still sees the original first word.
[[noinline]] global u32 qualified_seed(in u32 n) {
    struct seeded s = { 0 };
    seed_word(&s.sum, n);
    const struct seeded *p = &s;
    for (u32 i = 0; i < n; ++i) {
        s.salt += p->sum;
        s.sum = p->sum + i;
    }
    return read_seed(&s);
}

// A wide integer zero also defines pointer-width floating fields.
struct fp_seed { fptr x; fptr y; fptr z; fptr w; };
[[noinline]] static fptr read_fp(in const struct fp_seed *p) { return p->x + p->y; }
[[noinline]] global fptr float_seed(in u32 n) {
    struct fp_seed s = { 0 };
    for (u32 i = 0; i < n; ++i) s.x += 1.0fptr;
    return read_fp(&s);
}

// A subscript of a pointer to an interior element can go backwards.
[[noinline]] global u32 earlier_element(in u32 n, in i32 which) {
    struct seeded s = { 0, 0, { 3, 4, 5, 6 } };
    u32 *p = &s.lane[1];
    for (u32 i = 0; i < n; ++i) {
        s.lane[0] += 1u32;
        p[which] += 2u32;
    }
    return read_seed(&s) + s.lane[0];
}

// The second parameter may still need the first parameter's old value.
[[noinline]] static void read_and_seed(in u32 *p, in const u32 *q) {
    u32 n = *q;
    *p = 2u32 * n;
}

// This reader takes the old word even though the other argument
// overwrites it on every path. The first update can also be skipped.
[[noinline]] global u32 carried_seed(in u32 n, in u32 value) {
    struct seeded s;
    seed_word(&s.sum, value);
    s.salt = n;
    for (u32 i = 0; i < n; ++i) {
        s.sum += i;
        s.lane[i & 3u32] = i;
    }
    read_and_seed(&s.sum, &s.sum);
    return read_seed(&s);
}

[[noinline]] global u32 shared_seed(in u32 n) {
    struct seeded s = { 0 };
    s.sum = n + 3u32;
    read_and_seed(&s.sum, &s.sum);
    for (u32 i = 0; i < n; ++i) s.sum += i;
    return read_seed(&s);
}

[[noinline]] global u32 skipped_seed(in u32 n, in u32 value) {
    struct seeded s = { 0 };
    s.sum = 72u32;
    maybe_seed(&s.sum, value);
    for (u32 i = 0; i < n; ++i) s.sum += i;
    return read_seed(&s);
}

// The constant bit count bounds one call only. Another call of the
// same helper in the function can reach a different earlier element.
[[noinline]] static u64 high_bits(in const u64 *v, in u32 count) {
    return *v >> ((64u32 - count) & 63u32);
}
[[noinline]] global u32 bit_index(in u64 v, in u32 n) {
    u64 bits = v;
    struct seeded s = { 0u32, 0u32, { 1u32, 2u32, 3u32, 4u32 } };
    for (u32 i = 0; i < n; ++i) {
        s.sum += 3u32;
        s.lane[0] += 1u32;
        s.lane[1u64 + high_bits(&bits, 1u32)] += s.sum;
        s.lane[3u64 - high_bits(&bits, 2u32)] += 2u32;
    }
    return read_seed(&s) + s.lane[0] + s.lane[2];
}

// A narrow view aliases the whole salt word, even when the sum
// next to it is initialized and observed independently.
[[noinline]] global u32 adjacent_view(in u32 n) {
    struct seeded s = { 0 };
    seed_word(&s.sum, n);
    s.salt = 0xffffffffu32;
    for (u32 i = 0; i < n; ++i) {
        s.sum += n;
        *((u8*)&s.salt) = 0u8;
        s.salt -= 1u32;
    }
    return read_seed(&s);
}

global u32 test_entry() {
    top_cell = 9u32;
    conditional_cell = 4u32;
    $::runtime(top_tested(0u32));
    $::runtime(conditional(6u32, 0u32));
    if (top_cell != 9u32 || conditional_cell != 4u32) return 1u32;
    $::runtime(top_tested(4u32));
    $::runtime(conditional(6u32, 2u32));
    if (top_cell != 23u32 || conditional_cell != 113u32) return 2u32;
    pair_cell = 2u32;
    $::runtime(pair(0u32));
    if (pair_cell != 2u32) return 3u32;
    $::runtime(pair(4u32));
    if (pair_cell != 180u32) return 4u32;
    write_cell = 1u32;
    read_cell = 1u32;
    clear_cell = 1u32;
    values[0] = 1u32;
    values[1] = 2u32;
    values[2] = 3u32;
    $::runtime(calls_write(3u32));
    $::runtime(calls_read(3u32));
    $::runtime(calls_clear(3u32));
    if (write_cell != 34u32 || read_cell != 12u32 || clear_cell != 102u32) return 5u32;
    volatile_cell = 3u32;
    atomic_cell = 4u32;
    $::runtime(effectful(4u32));
    if (volatile_cell != 9u32 || atomic_cell != 10u32) return 6u32;
    recurrence_cell = 2u32;
    mixed_cell = 3u32;
    $::runtime(recurrence(3u32));
    $::runtime(mixed_recurrence(2u32, (bool)1u32));
    if (recurrence_cell != 8u32 || mixed_cell != 8u32) return 7u32;
    type_cell = 2u32;
    floats[0] = 1.0f32;
    floats[1] = 4.0f32;
    if ($::runtime(typed_load(2u32, floats)) != 5.0f32 || type_cell != 3u32) return 8u32;
    values[0] = 9u32;
    values[1] = 4u32;
    values[2] = 6u32;
    values[3] = 2u32;
    if ($::runtime(minimum_index(values, 1u32)) != 0u32 ||
        $::runtime(minimum_index(values, 4u32)) != 3u32) return 9u32;
    exit_cell = 2u32;
    if ($::runtime(exit_pair(4u32, 0u32)) != 10u32 || exit_cell != 2u32) return 10u32;
    if ($::runtime(exit_pair(4u32, 1u32)) != 42u32 || exit_cell != 24u32) return 11u32;
    rotated_cell = 5u32;
    $::runtime(rotated(0u32));
    if (rotated_cell != 5u32) return 12u32;
    $::runtime(rotated(4u32));
    if (rotated_cell != 47u32) return 13u32;
    struct totals *none = 0;
    $::runtime(pointer_sum(none, 0u32));
    $::runtime(pointer_parts(none, 0u32));
    $::runtime(pointer_both(none, 0u32));
    $::runtime(pointer_last(none, 0u32));
    $::runtime(pointer_some(none, 0u32, 1u32));
    $::runtime(pointer_index((u32 *)none, 1u32, 0u32));
    $::runtime(pointer_rare(none, 5u32, 0u32));
    struct totals t[3] = {};
    t[0].sum = 1u32;
    $::runtime(pointer_sum(&t[0], 4u32));
    if (t[0].sum != 15u32) return 14u32;
    $::runtime(pointer_parts(&t[0], 10u32));
    if (t[0].sum != 300u32 || t[0].parts[1] != 9u32) return 15u32;
    $::runtime(pointer_last(&t[0], 4u32));
    if (t[0].last != 9u32 || t[0].parts[3] != 3u32) return 16u32;
    $::runtime(pointer_some(&t[0], 4u32, 0u32));
    if (t[0].sum != 300u32) return 17u32;
    $::runtime(pointer_some(&t[0], 4u32, 1u32));
    if (t[0].sum != 7508u32) return 18u32;
    $::runtime(pointer_rare(&t[0], 4u32, 2u32));
    if (t[0].sum != 7513u32) return 19u32;
    u32 a[16] = { [12] = 3u32, 1u32, 7u32 };
    $::runtime(pointer_index(a, 1u32, 3u32));
    if (a[14] != 12u32) return 20u32;
    $::runtime(pointer_alias(a, &a[12], 3u32));
    if (a[13] != 20u32) return 21u32;
    t[0].sum = 0u32;
    t[0].last = 1u32;
    t[1].sum = 0u32;
    t[1].last = 0u32;
    $::runtime(pointer_moves(&t[0], 4u32));
    if (t[0].sum != 0u32 || t[1].sum != 6u32) return 22u32;
    t[2].sum = 5u32;
    t[2].last = 1u32;
    $::runtime(pointer_both(&t[2], 4u32));
    if (t[2].sum != 11u32 || t[2].last != 15u32) return 24u32;
    shared.sum = 1u32;
    $::runtime(pointer_call(&shared, 3u32));
    if (shared.sum != 12u32) return 23u32;
    u32 samples[3] = {1u32, 2u32, 3u32};
    if ($::runtime(final_record(0u32, samples)) != 5u32 ||
        $::runtime(final_record(3u32, samples)) != 79u32) return 25u32;
    if ($::runtime(borrowed_word(4u32, 2u32)) != 261u32 ||
        $::runtime(borrowed_word(4u32, 5u32)) != 276u32) return 26u32;
    if ($::runtime(cold_observer(4u32, 1u32)) != 15u32 ||
        $::runtime(cold_observer(4u32, 0u32)) != 18u32) return 27u32;
    if ($::runtime(borrowed_tail(0u32, 0u32)) != 9u32 ||
        $::runtime(borrowed_tail(4u32, 0u32)) != 45u32 ||
        $::runtime(borrowed_tail(6u32, 3u32)) != 99u32) return 28u32;
    if ($::runtime(separate_fields(4u32)) != 28u32) return 29u32;
    if ($::runtime(seeded_fields(0u32, 19u32)) != 27u32 ||
        $::runtime(seeded_fields(4u32, 3u32)) != 18u32) return 30u32;
    u32 partial = $::runtime(partial_seed(9u32));
    if (partial != 0xfffffefeu32 && partial != 0x00fffffdu32) return 31u32;
    if ($::runtime(initial_fields(4u32, 0u32)) != 12u32 ||
        $::runtime(initial_fields(4u32, 1u32)) != 19u32) return 32u32;
    if ($::runtime(earlier_element(4u32, -1i32)) != 15u32 ||
        $::runtime(earlier_element(4u32, 1i32)) != 7u32) return 33u32;
    if ($::runtime(shared_seed(4u32)) != 20u32 ||
        $::runtime(skipped_seed(4u32, 0u32)) != 78u32 ||
        $::runtime(skipped_seed(4u32, 9u32)) != 15u32) return 34u32;
    if ($::runtime(bit_index(0u64, 2u32)) != 12u32 ||
        $::runtime(bit_index(0xffffffffffffffffu64, 2u32)) != 25u32) return 35u32;
    if ($::runtime(whole_pair(4u32, 1u32)) != 12u32 ||
        $::runtime(whole_pair(5u32, 9u32)) != 10u32) return 37u32;
    if ($::runtime(qualified_seed(4u32)) != 30u32) return 38u32;
    if ($::runtime(carried_seed(0u32, 17u32)) != 34u32 ||
        $::runtime(carried_seed(4u32, 7u32)) != 30u32) return 39u32;
    if ($::runtime(float_seed(5u32)) != 5.0fptr) return 40u32;
    u32 viewed = $::runtime(adjacent_view(1u32));
    if (viewed != 0xffffff01u32 && viewed != 0x01000000u32) return 36u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
