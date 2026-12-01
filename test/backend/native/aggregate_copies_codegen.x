// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Record copies and initializers whose code aggregate_copies_codegen.cmake
// checks: no byte loops, no temporaries, and one copy in address order.

struct motion { i32 walk; i32 dash; i32 jump; i32 fall; };
struct row { struct motion mot; i32 harm; i32 heal; u8 name[8]; };
struct pair { i32 k; i32 l; };
struct big { u32 v[64]; };

global void copy_row(in struct row *to, in const struct row *r) {
    *to = *r;
}

global void copy_big(in struct big *to, in const struct big *from) {
    *to = *from;
}

global void literal_row(in struct row *to, in i32 dash) {
    *to = (struct row){ .mot.dash = dash };
}

global void with_dash(in struct row *to, in const struct row *r, in i32 dash) {
    *to = (struct row){ *r, .mot.dash = dash };
}

global void update_harm(in struct row *r, in i32 harm) {
    *r = (struct row){ *r, .harm = harm };
}

global struct big literal_source, literal_destination;
global void literal_distinct() {
    literal_destination = (struct big){ literal_source, .v[5] = 123 };
}
global void literal_forward(in u32 *p) {
    *(struct big *)p = (struct big){ *(const struct big *)(p + 1), .v[5] = 123 };
}
global void literal_backward(in u32 *p) {
    *(struct big *)(p + 1) = (struct big){ *(const struct big *)p, .v[5] = 123 };
}
global void literal_overlap(in struct big *p, in const struct big *q) {
    *p = (struct big){ *q, .v[5] = 123 };
}

global i32 consume(in const struct pair *p);

global i32 pair_entries(in i32 v) {
    struct pair p = { v, 2 };
    return consume(&p);
}

global volatile struct pair device;

global void store_device(in const struct pair *p) {
    device = *p;
}

struct port16 { u16 a[3]; };
struct port64 { u64 a[2]; };
struct packed_port [[packed]] { u8 prefix; u32 word; };
global volatile struct port16 port16;
global volatile struct port64 port64;
global volatile struct packed_port packed_port;

global void store_port16(in const struct port16 *p) { port16 = *p; }
global void store_port64(in const struct port64 *p) { port64 = *p; }
global void store_packed_port(in const struct packed_port *p) { packed_port = *p; }
global void read_port64(in struct port64 *p) { *p = port64; }
