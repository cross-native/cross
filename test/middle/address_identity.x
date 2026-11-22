// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef struct Cell { i32 mark; f32 gain; } Cell;
typedef struct ShortRow { Cell first; i32 spare[3]; } ShortRow;
typedef struct LongRow { Cell first; Cell second; } LongRow;
typedef union Rows { ShortRow short_row; LongRow long_row; } Rows;
typedef struct Packet { i32 choice; Rows rows; } Packet;
typedef struct Layer { Packet packet; } Layer;

[[noinline]] global void write_gain(Packet *p, f32 value) {
    ((p->choice == 7) ? &p->rows.short_row.first : &p->rows.long_row.first)->gain = value;
}
[[noinline]] global Cell *shared_prefix(Packet *p) {
    return (p->choice == 7) ? &p->rows.short_row.first : &p->rows.long_row.first;
}
[[noinline]] global void write_plain(Packet *p, f32 value) {
    p->rows.short_row.first.gain = value;
}
[[noinline]] global i32 nested_read(Layer *p, i32 flag) {
    return *(flag ? &p->packet.rows.short_row.first.mark : &p->packet.rows.long_row.first.mark);
}
[[noinline]] global void nested_write(Layer *p, i32 flag, i32 value) {
    *(flag ? &p->packet.rows.short_row.first.mark : &p->packet.rows.long_row.first.mark) = value;
}
[[noinline]] global Cell *distinct_cell(Packet *p) {
    return p->choice ? &p->rows.long_row.first : &p->rows.long_row.second;
}
[[noinline]] global void write_double(f64 *p, f64 value) { *p = value; }
[[noinline]] global f32 read_gain(Packet *p) { return p->rows.long_row.first.gain; }
[[noinline]] global f64 read_double(f64 *p) { return *p; }
[[noinline]] global f32 write_and_use(Packet *p, f32 value) {
    p->rows.long_row.first.gain = value;
    return value + 2.0f32;
}
// Two differently typed accesses can have equal addresses. Each access
// retains the union's alias classes even after its address is shared.
typedef union Bits { i32 word; f32 number; } Bits;
[[noinline]] global i32 union_bits(Bits *p) {
    p->word = 0;
    p->number = 1.0f32;
    return p->word;
}
// Address sharing also preserves strict-aliasing precision for independent
// integer and floating accesses through pointers obtained from records.
typedef struct Integers { i32 value; } Integers;
typedef struct Floats { f32 value; } Floats;
[[noinline]] global i32 typed_access(Integers *p, Floats *q) {
    i32 before = p->value;
    q->value = 3.0f32;
    return before + p->value;
}

static Layer shared_layer;
[[noinline]] global Cell *global_prefix(i32 flag) {
    return flag ? &shared_layer.packet.rows.short_row.first : &shared_layer.packet.rows.long_row.first;
}
// Keep real control-flow diamonds: the stores distinguish the paths,
// while their addresses still name the same union prefix at the join.
[[noinline]] global void diamond_write(Packet *p, i32 flag, i32 value) {
    Cell *cell;
    if (flag) {
        p->choice = 11;
        cell = &p->rows.short_row.first;
    } else {
        p->choice = 19;
        cell = &p->rows.long_row.first;
    }
    cell->mark = value;
}
[[noinline]] global void diamond_nested(Packet *p, i32 flags, i32 value) {
    Cell *cell;
    if (flags & 1) {
        if (flags & 2) {
            p->choice = 23;
            cell = &p->rows.short_row.first;
        } else {
            p->choice = 31;
            cell = &p->rows.long_row.first;
        }
    } else {
        p->choice = 37;
        cell = &p->rows.short_row.first;
    }
    cell->mark = value;
}
[[noinline]] global void diamond_global(i32 flag, i32 value) {
    Cell *cell;
    if (flag) {
        shared_layer.packet.choice = 41;
        cell = &shared_layer.packet.rows.short_row.first;
    } else {
        shared_layer.packet.choice = 43;
        cell = &shared_layer.packet.rows.long_row.first;
    }
    cell->mark = value;
}
[[noinline]] global i32 diamond_local(i32 flag) {
    Packet local;
    Cell *cell;
    if (flag) {
        local.choice = 47;
        cell = &local.rows.short_row.first;
    } else {
        local.choice = 53;
        cell = &local.rows.long_row.first;
    }
    cell->mark = 59;
    return local.rows.long_row.first.mark + local.choice;
}

static f64 saved_double;
[[noinline]] global void write_two_doubles(f64 *p, f64 value) {
    p[1] = value;
    saved_double = value;
}
[[noinline]] global f64 read_saved_double() { return saved_double; }
[[noinline]] global void write_volatile(volatile f64 *p, f64 value) { *p = value; }

global u32 test_entry() {
    Layer layer;
    Packet *p = &layer.packet;
    for (i32 i = 0; i < 2; ++i) {
        p->choice = i ? 7 : 0;
        p->rows.long_row.first.mark = 13;
        p->rows.long_row.second.mark = 29;
        write_gain(p, $::runtime(1.5f32));
        if (read_gain(p) != 1.5f32) return 1u32;
        if (shared_prefix(p) != &p->rows.long_row.first) return 2u32;
        if (nested_read(&layer, i) != 13) return 3u32;
        nested_write(&layer, i, 31);
        if (p->rows.long_row.first.mark != 31) return 4u32;
        if (distinct_cell(p)->mark != (i ? 31 : 29)) return 5u32;
        write_plain(p, $::runtime(-0.25f32));
        if (read_gain(p) != -0.25f32) return 6u32;
        if (write_and_use(p, $::runtime(3.5f32)) != 5.5f32) return 7u32;
        if (read_gain(p) != 3.5f32) return 8u32;
    }
    for (i32 flags = 0; flags < 4; ++flags) {
        diamond_write(p, flags & 1, 61 + flags);
        if (p->rows.long_row.first.mark != 61 + flags ||
            p->choice != ((flags & 1) ? 11 : 19)) return 15u32;
        diamond_nested(p, flags, 67 + flags);
        if (p->rows.long_row.first.mark != 67 + flags ||
            p->choice != ((flags & 1) ? ((flags & 2) ? 23 : 31) : 37)) return 16u32;
        diamond_global(flags & 1, 71 + flags);
        if (shared_layer.packet.rows.long_row.first.mark != 71 + flags ||
            shared_layer.packet.choice != ((flags & 1) ? 41 : 43)) return 17u32;
        if (diamond_local(flags & 1) != ((flags & 1) ? 106 : 112)) return 18u32;
    }
    f64 wide;
    write_double(&wide, $::runtime(-1.25f64));
    if (read_double(&wide) != -1.25f64) return 9u32;
    f64 doubles[2];
    doubles[0] = 9.0f64;
    write_two_doubles(doubles, $::runtime(6.25f64));
    if (doubles[0] != 9.0f64 || read_double(&doubles[1]) != 6.25f64 ||
        read_saved_double() != 6.25f64) return 12u32;
    volatile f64 observed;
    write_volatile(&observed, $::runtime(2.75f64));
    if (observed != 2.75f64) return 13u32;
    if (global_prefix($::runtime(0)) != &shared_layer.packet.rows.long_row.first ||
        global_prefix($::runtime(1)) != &shared_layer.packet.rows.long_row.first) return 14u32;
    Bits bits;
    if (union_bits(&bits) != 1065353216) return 10u32;
    Integers ints; Floats floats;
    ints.value = 17;
    if (typed_access(&ints, &floats) != 34 || floats.value != 3.0f32) return 11u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
