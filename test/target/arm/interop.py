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
extern struct Pair from_x(u32, u32, struct Triple, u64, signed char);
extern int check_x(void);

struct Pair from_c(u32 x, u32 y, struct Triple t, u64 z, signed char b) {
    struct Pair p = {x + t.b + (u32)(z >> 32) + b, y + t.a + t.c + (u32)z};
    return p;
}
int test_main(void) {
    struct Triple t = {4, 5, 6};
    struct Pair p = from_x(2, 3, t, 0x500000006ULL, -3);
    if (p.a != 9 || p.b != 19) return 1;
    return check_x();
}
"""
x = records + """
global struct Pair from_c(u32 x, u32 y, struct Triple t, u64 z, i8 b);

global struct Pair from_x(u32 x, u32 y, struct Triple t, u64 z, i8 b) {
    struct Pair p = {x + t.b + (u32)(z >> 32) + b, y + t.a + t.c + (u32)z};
    return p;
}
global i32 check_x() {
    struct Triple t = { 1, 2, 3 };
    struct Pair p = from_c(7, 8, t, 0x300000001u64, -5);
    return p.a != 7 || p.b != 13;
}
"""
(work / "peer.c").write_text("typedef unsigned u32; typedef unsigned long long u64;\n" + c)
(work / "peer.x").write_text(x)
for target, cpu, arch, abi, fp in [
    ("arm", "arm926", "armv4t", "aapcs", ["-mfloat-abi=soft"]),
    ("armv7", "cortex-a9", "armv7-a", "aapcs_vfp", ["-mfloat-abi=hard", "-mfpu=vfpv3-d16"]),
]:
    opts = ["-target", target + "-none-eabi"]
    run(assembler, *opts, Path(__file__).with_name("start.s"), "-o", work / "start.o")
    for compiler in compilers:
        clang = ["--target=arm-none-eabi"] if compiler == "clang" else []
        run(compiler, *clang, "-march=" + arch, *fp, "-marm", "-O2", "-ffreestanding",
            "-c", work / "peer.c", "-o", work / "c.o")
        for level in ("-O0", "-O2", "-Os"):
            run(cc, *opts, level, "-fcheck-machine-writes", "-mabi=" + abi,
                "-c", work / "peer.x", "-o", work / "x.o")
            run(ld, work / "start.o", work / "c.o", work / "x.o", "-o", work / "check")
            run(qemu, "-cpu", cpu, work / "check")
