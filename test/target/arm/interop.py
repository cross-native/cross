# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Link C and Cross callers and callees into a single freestanding program."""
import shutil
import subprocess
import sys
from pathlib import Path

cc, assembler, ld, directory = sys.argv[1:]
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
qemu = shutil.which("qemu-arm") or shutil.which("qemu-arm-static")
compilers = [tool for tool in ("arm-none-eabi-gcc", "clang") if shutil.which(tool)]
if not qemu or not compilers:
    sys.exit(77)


def run(*args):
    subprocess.run(args, timeout=60, check=True)


records = """
struct Triple { u32 a, b, c; };
struct Pair { u32 a, b; };
"""
c = records + """
typedef u32 v2 __attribute__((vector_size(8)));
typedef u32 v4 __attribute__((vector_size(16)));
extern v4 change_x(v2, v4, v2);
v2 combine_c(v2 x, v2 y) { return x + y; }

extern struct Pair from_x(u32, u32, struct Triple, u64, signed char);
extern int check_x(void);
extern double scale_x(float, double, unsigned, double);
double choose_c(float a, double b, unsigned n, double c) { return n == 5 ? b : c; }

struct Pair from_c(u32 x, u32 y, struct Triple t, u64 z, signed char b) {
    struct Pair p = {x + t.b + (u32)(z >> 32) + b, y + t.a + t.c + (u32)z};
    return p;
}
int test_main(void) {
    struct Triple t = {4, 5, 6};
    struct Pair p = from_x(2, 3, t, 0x500000006ULL, -3);
    if (p.a != 9 || p.b != 19) return 1;
    union { double d; u64 u; } scaled = {scale_x(1.5f, 4.0, 6, -0.5)};
    if (scaled.u != 0x4027000000000000ULL) return 2;
#ifndef CORE_VECTOR_ABI
    v2 a = {3, 4}, b = {8, 16};
    v4 v = {10, 11, 12, 13};
    v4 z = change_x(a, v, b);
    if (z[0] != 21 || z[1] != 11 || z[2] != 12 || z[3] != 33) return 8;
#endif
    return check_x();
}
"""
x = records + """
typedef u32 v2 [[vector_size(8)]];
typedef u32 v4 [[vector_size(16)]];
global v2 combine_c(v2 x, v2 y);
global v4 change_x(v2 a, v4 v, v2 b) {
    v2 t = combine_c(a, b);
    v[0] += t[0];
    v[3] += t[1];
    return v;
}

global f64 choose_c(f32 a, f64 b, u32 n, f64 c);
global f64 scale_x(f32 a, f64 b, u32 n, f64 c) { return (f64)a * b + (f64)n + c; }
global struct Pair from_c(u32 x, u32 y, struct Triple t, u64 z, i8 b);

global struct Pair from_x(u32 x, u32 y, struct Triple t, u64 z, i8 b) {
    struct Pair p = {x + t.b + (u32)(z >> 32) + b, y + t.a + t.c + (u32)z};
    return p;
}
global i32 check_x() {
    struct Triple t = { 1, 2, 3 };
    struct Pair p = from_c(7, 8, t, 0x300000001u64, -5);
    if (choose_c(3.5f32, -1.75, 5, 2.25) != -1.75) return 3;
    return p.a != 7 || p.b != 13;
}
"""
# A double leaves s1 free. Both pairs of doubles must have separate
# consecutive registers. Once all eight doubles are taken, the ninth
# goes on the stack and the record cannot straddle r3 and the stack.
mixed = """
struct Doubles { f64 p, q; };
struct Singles { f32 p, q, r, s; };
struct Row { f32 v[3]; };
"""
parameters = """f32 a, f64 b, f32 c, struct Doubles d, struct Doubles e, struct Singles f"""
overflow = """u32 a, u32 b, u32 c, f64 d0, f64 d1, f64 d2, f64 d3, f64 d4, f64 d5,
              f64 d6, f64 d7, f64 d8, struct Triple t, u32 last"""
# s1 is the only free single after the seven doubles. The row closes
# the VFP bank, so the trailing single must also travel on the stack.
holes = """f32 a, f64 b, f64 c, f64 d, f64 e, f64 f, f64 g, f64 h, struct Row row, f32 last"""
row_body = """
    row.v[0] += last;
    row.v[1] += a;
    row.v[2] += (f32)h;
    return row;
"""
body = """
    struct Doubles x = {a + b + c + d.p + d.q, e.p + e.q + f.p + f.q + f.r + f.s};
    return x;
"""
overflow_body = "return t.a + t.b + t.c + last + (u32)d8 + a + b + c;"
calls = """
    struct Doubles d = {4, 5}, e = {6, 7};
    struct Singles f = {8, 9, 10, 11};
    struct Doubles r = mixed_PEER(1, 2, 3, d, e, f);
    if (r.p != 15 || r.q != 51) return 4;
    if (overflow_PEER(2, 3, 4, 0, 1, 2, 3, 4, 5, 6, 7, 8, t, 13) != 30 + t.a + t.b + t.c) return 5;
    if (variadic_PEER(1.25, 42, 2.5, 45) != 90.75) return 6;
    struct Row row = {{1, 2, 3}};
    struct Row result = row_PEER(4, 5, 6, 7, 8, 9, 10, 11, row, 12);
    if (result.v[0] != 13 || result.v[1] != 6 || result.v[2] != 14) return 7;
"""
c_extra = mixed + f"""
#include <stdarg.h>
extern struct Doubles mixed_x({parameters});
extern u32 overflow_x({overflow});
extern f64 variadic_x(f64 n, ...);
extern struct Row row_x({holes});
struct Row row_c({holes}) {{ {row_body} }}
struct Doubles mixed_c({parameters}) {{ {body} }}
u32 overflow_c({overflow}) {{ {overflow_body} }}
f64 variadic_c(f64 n, ...) {{
    va_list ap;
    va_start(ap, n);
    n += va_arg(ap, int);
    n += va_arg(ap, double);
    n += va_arg(ap, int);
    va_end(ap);
    return n;
}}
"""
x_extra = mixed + f"""
global struct Doubles mixed_c({parameters});
global u32 overflow_c({overflow});
global f64 variadic_c(f64 n, ...);
global struct Row row_c({holes});
global struct Row row_x({holes}) {{ {row_body} }}
global struct Doubles mixed_x({parameters}) {{ {body} }}
global u32 overflow_x({overflow}) {{ {overflow_body} }}
[[variadic(void *ap "va_list")]]
global f64 variadic_x(f64 n, ...) {{
    n += $::variadic_next(ap, i32);
    n += $::variadic_next(ap, f64);
    n += $::variadic_next(ap, i32);
    return n;
}}
"""
for target, cpu, arch, abi, fp in [
    ("arm", "arm926", "armv4t", "aapcs", ["-mfloat-abi=soft"]),
    ("armv5te", "arm926", "armv5te", "aapcs", ["-mfloat-abi=soft"]),
    ("armv6k", "arm11mpcore", "armv6k", "aapcs", ["-mfloat-abi=softfp", "-mfpu=vfpv2"]),
    ("armv6k", "arm11mpcore", "armv6k", "aapcs_vfp", ["-mfloat-abi=hard", "-mfpu=vfpv2"]),
    ("armv7", "cortex-a9", "armv7-a", "aapcs", ["-mfloat-abi=softfp", "-mfpu=vfpv3-d16"]),
    ("armv7", "cortex-a9", "armv7-a", "aapcs_vfp", ["-mfloat-abi=hard", "-mfpu=vfpv3-d16"]),
    ("armv7", "cortex-a9", "armv7-a", "aapcs", ["-mfloat-abi=softfp", "-mfpu=neon"]),
    ("armv7", "cortex-a9", "armv7-a", "aapcs_vfp", ["-mfloat-abi=hard", "-mfpu=neon"]),
]:
    opts = ["-target", target + "-none-eabi"]
    if "-mfpu=neon" in fp:
        opts.append("-mneon")
    peer_c, peer_x = c, x
    if target in ("armv6k", "armv7"):
        peer_c = c.replace(records, records + c_extra).replace(
            "    return check_x();", calls.replace("PEER", "x") + "    return check_x();")
        peer_x = x.replace(records, records + x_extra).replace(
            "    return p.a", calls.replace("PEER", "c") + "    return p.a")
    (work / "peer.c").write_text("typedef unsigned u32; typedef unsigned long long u64;\n"
                                 "typedef float f32; typedef double f64;\n" + peer_c)
    (work / "peer.x").write_text(peer_x)
    run(assembler, *opts[:2], Path(__file__).with_name("start.s"), "-o", work / "start.o")
    for compiler in compilers:
        clang = ["--target=arm-none-eabi"] if compiler == "clang" else []
        # Clang uses the core-register convention for vector arguments
        # without NEON even under the hard-float ABI. Test VFPv2 vectors
        # with GCC and VFPv3 vectors with both compilers.
        vector_flags = []
        if clang and abi == "aapcs_vfp":
            vector_flags = ["-mfpu=neon"] if target == "armv7" else ["-DCORE_VECTOR_ABI"]
        run(compiler, *clang, "-march=" + arch, *fp, *vector_flags, "-marm", "-O2", "-ffreestanding",
            "-c", work / "peer.c", "-o", work / "c.o")
        modes = ("-marm", "-mthumb") if target == "armv7" or abi == "aapcs" else ("-marm",)
        for mode in modes:
            for level in ("-O0", "-O2", "-Os"):
                run(cc, *opts, mode, level, "-fcheck-machine-writes", "-mabi=" + abi,
                    "-c", work / "peer.x", "-o", work / "x.o")
                run(ld, work / "start.o", work / "c.o", work / "x.o", "-o", work / "check")
                run(qemu, "-cpu", cpu, work / "check")

# Hard-float calling conventions still use d registers for doubles on
# FPv4-SP. The integer comes first to catch a hidden result pointer.
opts = ["-target", "thumbv7em-none-eabihf"]
(work / "start.s").write_text(".thumb\n.global _start\n.thumb_func\n_start: bl check\nmovs r7,#1\nsvc #0\n")
run(assembler, *opts, work / "start.s", "-o", work / "start.o")
shared = """
struct Quad { f32 x, y, z, w; };
"""
(work / "peer.c").write_text("typedef float f32;\n" + shared + """
extern struct Quad bump(unsigned, struct Quad, double);
int check(void) {
    struct Quad q = bump(21, (struct Quad){ 3, 4, 5, 6 }, 2.5);
    return q.x != 24 || q.y != 4 || q.z != 5 || q.w != 8.5;
}
""")
(work / "peer.x").write_text(shared + """
global struct Quad bump(u32 n, struct Quad q, f64 d) {
    q.x += (f32)n;
    q.w += (f32)d;
    return q;
}
""")
for compiler in compilers:
    clang = ["--target=thumbv7em-none-eabihf"] if compiler == "clang" else []
    run(compiler, *clang, "-mcpu=cortex-m4", "-mthumb", "-mfpu=fpv4-sp-d16", "-mfloat-abi=hard",
        "-O2", "-ffreestanding", "-c", work / "peer.c", "-o", work / "c.o")
    for level in ("-O0", "-O2", "-Os"):
        run(cc, *opts, level, "-fcheck-machine-writes", "-c", work / "peer.x", "-o", work / "x.o")
        run(ld, work / "start.o", work / "c.o", work / "x.o", "-o", work / "check")
        run(qemu, "-cpu", "cortex-m4", work / "check")

for target, cpu in (("thumbv7m-none-eabi", "cortex-m3"), ("thumbv7em-none-eabihf", "cortex-m4")):
    opts = ["-target", target]
    (work / "start.s").write_text(".thumb\n.global _start\n.thumb_func\n_start: bl test_main\nmovs r7,#1\nsvc #0\n")
    run(assembler, *opts, work / "start.s", "-o", work / "start.o")
    for level in ("-O2", "-Os"):
        run(cc, *opts, level, "-fcheck-machine-writes", "-c", Path(__file__).with_name("m_dispatch.x"),
            "-o", work / "x.o")
        run(ld, work / "start.o", work / "x.o", "-o", work / "check")
        run(qemu, "-cpu", cpu, work / "check")
