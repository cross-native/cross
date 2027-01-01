// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Locals of a function with direct goto labels live in registers: walk's
// loop leaves through a goto, and its sum and counter reach the label from
// the loop and from after it. dispatch takes the addresses of its labels,
// which have a single indirect predecessor.
// test_entry returns zero when every result matches the C reference in
// the comments, or the number of the first that differs; AArch64 calls it
// through test_main.

global u32 values[10] = {4u32, 9u32, 2u32, 7u32, 0u32, 5u32, 1u32, 8u32, 3u32, 6u32};

[[noinline]]
global u32 walk(in const u32 *list, in u32 count) {
    u32 sum = 0u32;
    u32 k = 0u32;
    for (; k < count; ++k) {
        if (list[k] == 0u32) goto done;
        sum = sum * 3u32 + list[k];
    }
    sum = sum ^ 0x55u32;
done:
    return sum + k;
}

[[noinline]]
global u32 dispatch(in const u32 *list, in u32 count) {
    u32 total = 1u32;
    u32 k = 0u32;
next:
    if (k == count) return total;
    label step = (list[k] & 1u32) != 0u32 ? dispatch::odd : dispatch::even;
    k += 1u32;
    goto step;
odd:
    total = total * 5u32 + k;
    goto next;
even:
    total = total + k * 7u32;
    goto next;
}

global u32 visits;

[[noinline]]
global u32 advance(u32 state) {
    visits += 1u32;
    return state + 5u32;
}

// A call on one arm needs the updated cursor on both sides of the
// join. The read past the call can use the cursor directly.
[[noinline]]
global u32 scan(const u32 *p, u32 n) {
    u32 total = 0u32;
    while (n-- != 0u32) {
        u32 x = *p++;
        if (x & 1u32) {
            total = advance(total);
            total += *p;
        }
        total += x;
    }
    return total;
}

// Even on the call path, the backedge needs the index again.
[[noinline]]
global const u32 *pick(uptr n, u32 key) {
    const u32 *found = &values[0];
    for (uptr i = 0; i < n; ++i) {
        const u32 *here = &values[i];
        if (*here != 0u32 && advance(*here) == key) {
            found = here;
            break;
        }
    }
    return found;
}

// Each indirect jump carries both the input word and the accumulated
// result. Only the flagged paths call advance.
#define STEP \
    if ($::expect(poll != 0u32, 0)) state = advance(state); \
    word = *stream++; \
    goto targets[word & 3u32]

[[noinline]]
global u32 interpret(const u32 *stream, u32 poll) {
    static const label targets[4] = {
        interpret::add, interpret::combine, interpret::scale, interpret::done
    };
    u32 word;
    u32 state = 1u32;
    STEP;
add:
    state += word;
    STEP;
combine:
    state ^= word;
    STEP;
scale:
    state *= word;
    STEP;
done:
    return state + word;
}
#undef STEP

// The first two arms have different call inputs. Sharing a call between
// them would lose which edge was taken.
[[noinline]]
global u32 routes(u32 a, u32 b, u32 flag) {
    static const label actions[2] = {routes::left, routes::right};
    u32 result = 42u32;
    if (flag == 0u32) {
        if (a) result = advance(a);
        goto actions[b & 1u32];
    }
    if (a) result = advance(b);
    goto actions[b & 1u32];
left:
    return result * 2u32;
right:
    return result + 1u32;
}

// Same machine state on every incoming edge, no conditional slow path.
// A speed build can put this small indirect jump in each handler.
[[noinline]]
global u32 process(const u32 *stream) {
    static const label steps[4] = {
        process::one, process::two, process::three, process::exit
    };
    u32 n = 0u32;
    goto steps[*stream++ & 3u32];
one:
    n += 1u32;
    goto steps[*stream++ & 3u32];
two:
    n *= 3u32;
    goto steps[*stream++ & 3u32];
three:
    n ^= 5u32;
    goto steps[*stream++ & 3u32];
exit:
    return n;
}

// The add handler reads either the running total from the dispatch
// or the doubled value from the preceding handler.
[[noinline, runtime_only]]
global u32 accumulate_stream(const u8 *cursor, u32 total) {
    static const label steps[4] = {finish, twice, add, reset};
    goto steps[*cursor++ & 3];
twice:
    total *= 2;
add:
    total += *cursor++;
    goto steps[*cursor++ & 3];
reset:
    total = *cursor++;
    goto steps[*cursor++ & 3];
finish:
    return total;
}

// An addressed target can also have a direct predecessor.
[[noinline]]
global u32 mixed(u32 v) {
    static const label targets[2] = {mixed::first, mixed::last};
    if (v > 10u32) {
        v += 5u32;
        goto last;
    }
    goto targets[v & 1u32];
first:
    return v * 2u32;
last:
    return v + 1u32;
}

// The table is shared by every path. The extra inputs are used only
// on some paths, but stay live throughout the loop.
[[noinline]] global u32 fold(const u8 *p, u32 x, u32 a, u32 b, u32 c) {
    static const label table[8] = {
        fold::done, fold::one, fold::two, fold::three,
        fold::four, fold::five, fold::six, fold::seven
    };
next:
    goto table[*p++ & 7u32];
one:
    x += a;
    goto next;
two:
    x *= b;
    goto next;
three:
    x ^= c;
    goto next;
four:
    x += b;
    goto next;
five:
    x ^= a;
    goto next;
six:
    x -= c;
    goto next;
seven:
    x = x ^ (x >> 2u32);
    goto next;
done:
    return x;
}

// Both arrays survive the calls. The input word dies after the
// second call, so saving it around just the first frees a register.
[[noinline]] global u32 mix(u32 a, u32 b) {
    visits += 1u32;
    return a ^ b;
}

[[noinline]] global u32 lookup(const u32 *p, const u32 *a, const u32 *b, u32 n) {
    static const label table[4] = { lookup::exit, lookup::one, lookup::two, lookup::three };
    u32 r = 0u32;
    u32 x;
next:
    x = *p++;
    goto table[x & 3u32];
one:
    r += a[x >> 2u32];
    goto next;
two:
    r ^= b[x >> 2u32];
    goto next;
three:
    r = mix(r, a[n]) + x + b[n];
    r = mix(r, x);
    r = mix(r, n);
    goto next;
exit:
    return r;
}

// The backedges forward poll through a conditional call. Keep its
// register through the join when only the slow path changes it.
[[noinline]] global u32 guarded(const u8 *stream, u32 poll, u32 a, u32 b) {
    static const label table[8] = {guarded::done, guarded::one, guarded::two, guarded::three,
                                    guarded::four, guarded::five, guarded::six, guarded::seven};
    u32 x = 1u32;
next:
    if ($::expect(poll != 0u32, 0)) {
        x = advance(x);
        poll = 0u32;
    }
    goto table[*stream++ & 7u32];
one:
    x += a;
    goto next;
two:
    poll = advance(b);
    goto next;
three:
    a ^= b;
    goto next;
four:
    b = advance(a);
    goto next;
five:
    b += x;
    goto next;
six:
    a -= x;
    goto next;
seven:
    poll = x;
    goto next;
done:
    return x + a + b;
}

// A handler can use both widths of a union without keeping it across
// the call in the other handler.
union Word { u32 part; u64 whole; };
[[noinline]] global u64 write_word(u32 which, u32 value, u64 base) {
    static const label table[2] = { write_word::slow, write_word::fast };
    goto table[which & 1u32];
fast:
    union Word word = { .whole = base };
    word.part = value;
    return word.whole;
slow:
    return mix(which, value);
}

// One jump reads its target from the constant table, the other from a
// variable. Both can share one dispatch.
[[noinline]] global u32 chosen(const u8 *p, u32 a, u32 b) {
    static const label table[4] = { chosen::done, chosen::add, chosen::blend, chosen::step };
    label next;
    goto table[*p++];
done:
    return a + b;
add:
    a += b;
    goto shared;
blend:
    a ^= b + 2u32;
    goto shared;
step:
    b += 3u32;
    next = table[b & 1u32];
    goto indirect;
shared:
    next = table[*p++];
indirect:
    goto next;
}

// Each handler forms records of its own, across calls and over several
// blocks.
struct Cell { u32 value; u32 tag; };
[[noinline]] global struct Cell make_cell(u32 value) {
    visits += 1u32;
    return (struct Cell){ .value = value, .tag = value & 7u32 };
}

[[noinline]] global u32 run_cells(const u8 *code, struct Cell *top) {
    static const label table[4] = { run_cells::stop, run_cells::push, run_cells::add, run_cells::flip };
    goto table[*code++ & 3u32];
push: {
        struct Cell made = make_cell(*code++);
        made.tag = advance(made.tag);
        *top++ = made;
        goto table[*code++ & 3u32];
    }
add: {
        struct Cell right = *--top;
        struct Cell left = *--top;
        struct Cell sum = { .value = left.value + right.value, .tag = 0u32 };
        if (left.tag > right.tag) sum.tag = advance(left.tag);
        else sum.tag = right.tag;
        *top++ = sum;
        goto table[*code++ & 3u32];
    }
flip: {
        struct Cell cell = *--top;
        if (*code++ & 1u32) cell.value ^= 0x55u32;
        *top++ = cell;
        goto table[*code++ & 3u32];
    }
stop:
    return (top - 1)->value * 100u32 + (top - 1)->tag;
}

// Several labels name the code of one handler.
[[noinline]] global u32 stacked(const u8 *code, u32 k) {
    static const label table[8] = {
        stacked::stop, stacked::a, stacked::b, stacked::c,
        stacked::d, stacked::e, stacked::a, stacked::stop
    };
    goto table[*code++ & 7u32];
a: b: c:
    k = k * 3u32 + 1u32;
    goto table[*code++ & 7u32];
d:
    k ^= 5u32;
e:
    k += 9u32;
    goto table[*code++ & 7u32];
stop:
    return k;
}

// This one lives through the dispatch.
[[noinline]] global u32 last_cell(const u8 *code) {
    static const label table[4] = { last_cell::stop, last_cell::set, last_cell::keep, last_cell::count };
    struct Cell last = { .value = 3u32, .tag = 4u32 };
    goto table[*code++ & 3u32];
set:
    last = make_cell(*code++);
    goto table[*code++ & 3u32];
keep:
    last.tag = advance(last.tag);
    goto table[*code++ & 3u32];
count:
    last.value += last.tag;
    goto table[*code++ & 3u32];
stop:
    return last.value * 100u32 + last.tag;
}

// An infrequent loop can still use each computed jump many times.
// The value load distinguishes the handlers. The store and both loads
// of the dispatch itself would otherwise be a common tail.
[[noinline, runtime_only]]
global u32 scatter(const u8 *p, const u32 *data, u32 *dest, u32 n) {
    static const label actions[5] = {scatter::stop, scatter::a, scatter::b, scatter::c, scatter::d};
    if ($::expect(n == 0u32, 1)) return 0u32;
    if ($::expect(n == 1u32, 1)) return 0u32;
    goto actions[*p++];
a:  *dest++ = data[0] * n + 7u32; goto actions[*p++];
b:  *dest++ = data[1] * n + 7u32; goto actions[*p++];
c:  *dest++ = data[2] * n + 7u32; goto actions[*p++];
d:  *dest++ = data[3] * n + 7u32; goto actions[*p++];
stop:
    return n;
}

// Test the poll and the out-of-range path after changing both the
// accumulator and the instruction pointer in the handlers.
[[noinline, runtime_only]]
global u32 guarded_switch(const u8 *code, u32 state, u32 poll) {
    for (;;) {
        if ($::expect(poll != 0u32, 0)) {
            state = advance(state);
            poll = 0u32;
        }
        switch (*code++) {
        case 0: return state;
        case 1: state += 7u32; break;
        case 2: state ^= 24u32; break;
        case 3: state *= 3u32; break;
        case 4: state -= 4u32; break;
        case 5: state |= 2u32; break;
        case 6: state >>= 1; break;
        case 7: poll = 1u32; break;
        case 8: state += *code++; break;
        default: return state + *code;
        }
    }
}

global u32 test_entry() {
    // walk(values, 10) stops at index 4: ((4*3+9)*3+2)*3+7, plus 4.
    if (walk(values, 10u32) != 206u32) return 1u32;
    // walk(values, 4) runs every pass: 202 ^ 0x55, plus 4.
    if (walk(values, 4u32) != 163u32) return 2u32;
    if (walk(values, 0u32) != 85u32) return 3u32;
    if (dispatch(values, 10u32) != 0x0000aefau32) return 4u32;
    u32 words[5] = {8u32, 5u32, 6u32, 4u32, 3u32};
    // Apply +8, xor 5, *6, +4, +3 to 1, adding 5 before each step when polling.
    if (interpret(words, 0u32) != 79u32 || visits != 0u32) return 5u32;
    if (interpret(words, 1u32) != 179u32 || visits != 5u32) return 6u32;
    if (routes(3u32, 2u32, 0u32) != 16u32) return 7u32;
    if (routes(3u32, 2u32, 1u32) != 14u32) return 8u32;
    if (routes(0u32, 1u32, 1u32) != 43u32 || visits != 7u32) return 9u32;
    if (process(words) != 7u32) return 10u32;
    if (mixed(11u32) != 17u32 || mixed(5u32) != 6u32 || mixed(8u32) != 16u32) return 11u32;
    u8 order[8] = {1, 2, 3, 4, 5, 6, 7, 0};
    if (fold(order, 1, 5, 7, 6) != 60u32) return 12u32;
    visits = 0u32;
    if (scan(words, 4u32) != 34u32 || visits != 1u32) return 13u32;
    if (scan(words, 1u32) != 8u32 || visits != 1u32) return 14u32;
    visits = 0u32;
    if (pick(6, 10u32) != &values[5] || visits != 5u32) return 15u32;
    if (pick(0, 10u32) != &values[0] || visits != 5u32) return 16u32;
    u32 keys[6] = {1, 6, 3, 5, 2, 0};
    u32 a[2] = {1, 9};
    u32 b[2] = {4, 11};
    visits = 0u32;
    if (lookup(keys, a, b, 1) != 24u32 || visits != 3u32) return 17u32;
    visits = 0u32;
    if (guarded(order, 1, 2, 3) != 25u32 || visits != 5u32) return 18u32;
    u8 stream[7] = {3, 8, 1, 5, 2, 7, 0};
    if (accumulate_stream(stream, 11) != 28 || accumulate_stream(stream + 4, 9) != 16) return 19u32;
    visits = 0u32;
    u64 updated = write_word(1, 37, 0x500000005u64);
    if (((u32)updated ^ (u32)(updated >> 32)) != 32u32) return 20u32;
    if (write_word(0, 7, 11) != 7u64 || visits != 1u32) return 21u32;
    if (chosen(order, 5, 7) != 15u32) return 22u32;
    // 30 with tag 11 and 13 with tag 10 add up to 43 with tag 16.
    struct Cell cells[4];
    u8 script[8] = {1, 30, 1, 13, 2, 3, 1, 0};
    visits = 0u32;
    if (run_cells(script, cells) != (43u32 ^ 0x55u32) * 100u32 + 16u32 || visits != 5u32) return 23u32;
    u8 changes[7] = {3, 2, 1, 9, 2, 3, 0};
    if (last_cell(changes + 2) != 1506u32 || last_cell(changes + 5) != 704u32) return 24u32;
    if (stacked(order, 1) != 190u32) return 25u32;
    u8 indices[5] = {4, 1, 3, 2, 0};
    u32 result[4];
    if (scatter(indices, words, result, 3u32) != 3u32 || result[0] != 19u32 ||
        result[1] != 31u32 || result[2] != 25u32 || result[3] != 22u32) return 26u32;
    u8 ops[12] = {1, 2, 3, 4, 5, 6, 7, 8, 4, 255, 9, 0};
    visits = 0u32;
    if (guarded_switch(ops, 3, 0) != 43u32 || visits != 1u32) return 27u32;
    if (guarded_switch(ops + 11, 7, 1) != 12u32 || visits != 2u32) return 28u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
