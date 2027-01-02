# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A record of vectors costs no more than a variable for each of them."""
import re
import subprocess
import sys

cc, arch = sys.argv[1:]
source = """
typedef i16 short8 [[ext_vector_type(8)]];
typedef f32 float4 [[ext_vector_type(4)]];
struct pair { short8 hi, lo; };
struct body { float4 pos, vel; f32 mass; i32 id; };
struct rows { float4 row[3]; };

[[always_inline]] static inline struct pair step(struct pair v, short8 rate) {
    struct pair r;
    r.hi = v.hi + v.lo;
    r.lo = v.lo - rate;
    return r;
}
global void recur_record(short8 *to, const struct pair *from, const short8 *rate, i32 n) {
    struct pair v = *from;
    const short8 r = *rate;
    do {
        *to++ = v.hi;
        v = step(v, r);
    } while (--n != 0);
}
global void recur_plain(short8 *to, const struct pair *from, const short8 *rate, i32 n) {
    short8 hi = from->hi, lo = from->lo;
    const short8 r = *rate;
    do {
        *to++ = hi;
        const short8 sum = hi + lo;
        lo = lo - r;
        hi = sum;
    } while (--n != 0);
}

// The velocity and the mass that did not change are not stored again.
global void move_record(struct body *b, f32 dt) {
    struct body t = *b;
    t.pos += t.vel * dt;
    t.id += 1;
    *b = t;
}
global void move_plain(struct body *b, f32 dt) {
    const float4 pos = b->pos + b->vel * dt;
    const i32 id = b->id + 1;
    b->pos = pos;
    b->id = id;
}

global void rotate_record(struct rows *to, const struct rows *from) {
    struct rows m = *from;
    const float4 first = m.row[0];
    m.row[0] = m.row[1] + m.row[2];
    m.row[2] = first;
    *to = m;
}
global void rotate_plain(struct rows *to, const struct rows *from) {
    const float4 first = from->row[0], second = from->row[1], third = from->row[2];
    to->row[0] = second + third;
    to->row[1] = second;
    to->row[2] = first;
}
"""
linux = ["-target", {"arm": "armv7-unknown-linux-gnueabihf"}.get(arch, f"{arch}-unknown-linux-gnu")]
targets = {
    "x86_64": [linux, [*linux, "-march=x86-64-v3"]],
    "aarch64": [linux],
    "arm": [linux, [*linux, "-march=cortex-a9", "-mneon"]],
    "powerpc": [linux, ["-mprofile=wii"]],
    "riscv": [["-target", f"riscv{bits}-unknown-linux-gnu"] for bits in (32, 64)],
    "mips": [[f"-mprofile={name}"] for name in ("n64", "psp-allegrex", "ps2-ee", "mips64-n64")],
}[arch]
with open("records.x", "w") as unit:
    unit.write(source)
for flags in targets:
    text = subprocess.run([cc, *flags, "-O2", "-fcheck-machine-writes", "-S", "records.x", "-o", "-"],
                          check=True, capture_output=True, text=True).stdout
    length, name = {}, None
    for line in text.splitlines():
        if label := re.match(r"(\w+):", line):
            name = label[1]
        elif name and re.match(r"\s+([a-z]|\.word)", line):
            length[name] = length.get(name, 0) + 1
    for kind in ("recur", "move", "rotate"):
        record, plain = (length[f"{kind}_{form}"] for form in ("record", "plain"))
        # Where a function spills, the order of its loads can cost a few.
        assert record <= plain + plain // 16, (flags, kind, record, plain, text)
