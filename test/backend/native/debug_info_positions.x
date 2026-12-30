// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
struct Row { u32 x[9]; };
global struct Row rows[2];
global volatile u32 tick;
global u32 join_row(u32 flag) {
    u32 partial = 17;
    partial += tick;
    struct Row row = flag ? rows[0] : rows[1];
    return row.x[0] + partial;
}

struct Data { u32 x[13]; };
global u32 hash(const struct Data *p);
global volatile u32 next;
global u32 common_row(u32 flag) {
    struct Data value;
    u32 progress = 9;
    if (flag) {
        value.x[0] = 23;
        progress ^= hash(&value);
    } else {
        value.x[0] = 42;
        progress -= hash(&value);
    }
    progress += next;
    progress += hash(&value);
    return progress;
}

global u32 counters[128];
global u32 advance(u32 total, u32 step, u32 count) {
    for (u32 index = 0; index < count; ++index) {
        total += index;
        counters[0] ^= step;
    }
    return total;
}
global u32 speculate(u32 input, u32 key, u32 n) {
    u32 h = input;
    for (u32 i = 0; i < n; ++i) {
        if (i & 1) {
            h ^= h;
            h ^= key + i;
        }
    }
    return h;
}
global u32 partial(u32 a, u32 b) {
    u32 folded = a;
    if (b) folded += next;
    u32 unused = counters[1];
    folded += 135;
    folded += 105;
    folded += 37;
    return folded ^ next;
}

global u32 convert(u32 x);
global u32 delayed(u32 left, u32 right, u32 state) {
    u32 value = left - right;
    u32 argument = convert(left ^ right);
    return value ^ argument ^ left ^ right ^ state;
}

global u32 forward_load(u32 *p, u32 n, u32 adjust) {
    u32 before_load = 7;
    if (n) *p = adjust;
    before_load += n;
    *p ^= adjust;
    return before_load;
}

global u32 mix(u64 input, u32 y);
global volatile u32 output;
global u32 again(u32 old, u32 guard, u32 fresh) {
    u32 first = old;
    if (guard) output = old;
    first = fresh;
    u32 called = mix((u64)0x24738abc99551104, old);
    return called ^ first;
}
