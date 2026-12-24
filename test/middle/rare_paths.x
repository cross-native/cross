// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// rare_paths.prof enters the first arm of `put` and the arm of `note` in one
// call of a hundred, and that of `scan` once per call.
struct Queue { i32 first, count, size, lost; i32 items[8]; };

[[noinline]] global i32 put(struct Queue* q, in i32 item) {
    if (q->count >= q->size) {
        q->lost = q->lost * 3 + item;
        q->size = (q->size | 0x1234) & 0x1b;
        return -1;
    }
    i32 at = q->first + q->count;
    if (at >= q->size) at -= q->size;
    q->items[at] = item;
    q->count = q->count + 1;
    return at + 0x4321;
}

[[noinline]] global i32 note(struct Queue* q, in i32 item) {
    i32 n = q->count;
    if (item < 0) {
        q->lost = (q->lost + item) * 5;
        q->size = (q->size | 0x100) & 0x1e;
        n += 0x1235;
    }
    q->items[0] = n;
    return (n ^ item) & ~7;
}

[[noinline]] global i32 scan(struct Queue* q) {
    i32 sum = 0;
    for (i32 i = 0; i < 8; i++) {
        if (q->items[i] == 77) {
            q->lost = (q->lost + i) * 7;
            q->first = (q->first | 0x100) & 0xf;
            sum += 0x1236;
        }
        sum = sum * 3 + q->items[i];
    }
    return sum;
}

global i32 test_entry() {
    struct Queue q = { .first = 1, .count = 0, .size = 3, .lost = 0 };
    if (put(&q, 5) != 0x4322 || put(&q, 6) != 0x4323 || put(&q, 7) != 0x4321 || put(&q, 8) != -1) return 1;
    if (q.first != 1 || q.count != 3 || q.lost != 8 || q.size != 19 || q.items[0] != 7 || q.items[1] != 5 || q.items[2] != 6) return 2;
    if (note(&q, 4) != 0 || q.items[0] != 3 || note(&q, -2) != (((3 + 0x1235) ^ -2) & ~7) || q.lost != 30 || q.size != 18) return 3;
    for (i32 i = 0; i < 8; i++) q.items[i] = i;
    q.items[1] = 77;
    if (scan(&q) != (0x1236 * 3 + 77) * 729 + 2 * 243 + 3 * 81 + 4 * 27 + 5 * 9 + 6 * 3 + 7 || q.lost != 217 || q.first != 1) return 4;
    return 0;
}
global i32 test_main() { return test_entry(); }
