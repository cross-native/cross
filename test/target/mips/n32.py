# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check both n32 byte orders, including calls across a partial link."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, assembler, ld, arch = sys.argv[1:]
readelf = shutil.which("readelf") or shutil.which("llvm-readelf")


def run(*args, reject=False):
    p = subprocess.run(args, capture_output=True, text=True, timeout=30)
    assert (p.returncode > 0 if reject else p.returncode == 0), (args, p.stderr)
    return p.stderr if reject else p.stdout


def header(file, order, flags):
    data = Path(file).read_bytes()
    assert data[:6] == b"\x7fELF\x01" + (b"\x01" if order == "little" else b"\x02")
    actual = int.from_bytes(data[36:40], order)
    assert actual & 0xfffff120 == flags, (file, hex(actual))
    if readelf:
        sections = run(readelf, "-SW", file)
        assert ".reginfo" in sections and ".MIPS.abiflags" in sections


Path("names.s").write_text("""
.set noreorder
.text
.globl probe
probe:
    daddu $t0,$a4,$a7
    jr $ra
    move $v0,$t0
""")
Path("callee.x").write_text("""
global u32 salt = 37;
global u32 *identity(u32 *p) { return p; }
global u32 increment(u32 n) { return n + 1; }
typedef f32 lane [[vector_size(4)]];
global lane first(lane x) { return x; }

struct pair { f32 a; f32 b; };
global struct pair flip(struct pair p) {
    struct pair result = {p.b, p.a};
    return result;
}

#ifndef SINGLE
global f128 echo(i32 k, f128 x) { return x; }
[[variadic(void *ap "va_list")]]
global f128 read_quad(i32 n, ...) { return $::variadic_next(ap, f128); }
#endif

[[variadic(void *ap "va_list")]]
global i32 check(i32 n, ...) {
    if (*$::variadic_next(ap, u32 *) != salt) return 1;
    if ($::variadic_next(ap, i128) != ((i128)1 << 90)) return 2;
    for (i32 i = 0; i < n; ++i)
        if ($::variadic_next(ap, i32) != -i) return 3;
    return 0;
}
""")
Path("start.x").write_text("""
u32 salt;
global u32 *identity(u32 *p);
global i32 check(i32 n, ...);
struct pair { f32 a; f32 b; };
global struct pair flip(struct pair p);
global f128 echo(i32 k, f128 x);
global f128 read_quad(i32 n, ...);
[[naked, clobber("v0", "a3", "memory")]]
static void finish(uptr n "v0", uptr code "a0") {
    $::_syscall();
    register void *link "ra";
    $::_jr(link);
}
[[abi("linux-start"), noreturn]]
global void _start(uptr argc, u8 *name) {
    if (argc != 1 || !name[0] || sizeof(uptr) != 4) finish(6058, 4);
    struct pair p0 = {1.0f32, 2.0f32};
    struct pair p1 = flip(p0);
    if (p1.a != p0.b || p1.b != p0.a) finish(6058, 5);
    f128 q = echo(1, 3.5f128);
    if (read_quad(1, q) != 3.5f128) finish(6058, 6);
    u32 *p = identity(&salt);
    finish(6058, (uptr)check(7, p, (i128)1 << 90, 0, -1, -2, -3, -4, -5, -6));
    $::trap();
}
""")

for tool, source in ((assembler, "names.s"), (cc, "callee.x")):
    for opts in (["-mprofile=ps2-n32"], ["-target", "mips64r5900el-ps2-elf", "-mnon-ieee-float"]):
        run(tool, *opts, *(["-DSINGLE", "-c"] if tool == cc else []), source, "-o", "ee.o")
        header("ee.o", "little", 0x20920020)

Path("saves.x").write_text("""
global void other();
global f64 live(f64 a, f64 b, f64 c, f64 d, f64 e, f64 f) {
    other();
    return a + b + c + d + e + f;
}
""")
Path("gp.s").write_text("""
.abicalls
.set noreorder
.text
.globl gp_setup
gp_setup:
    .cpsetup $25,8,gp_setup
    la $4,external
    .cpreturn
    jr $ra
    nop
""")
Path("empty.s").write_text(".text\nnop\n")
Path("custom.xm").write_text('abi "board" { inherits = "n32"; elf_abi_tag = "n32"; }')
run(cc, "-target", "mips-unknown-elf", "-march=mips3", "--model=custom.xm",
    "-mabi=board", "-c", "callee.x", "-o", "custom.o")
header("custom.o", "big", 0x20000020)

missing = []
for suffix, order in (("", "big"), ("el", "little")):
    machine = "mips64" + suffix
    target = ["-target", machine + "-unknown-linux-gnuabin32"]
    run(assembler, *target, "-n32", "names.s", "-o", "names.o")
    header("names.o", order, 0x80000020)
    assert (0x010b602d).to_bytes(4, order) in Path("names.o").read_bytes()
    run(assembler, *target, "-KPIC", "gp.s", "-o", "gp.o")
    assert (0x0399e021).to_bytes(4, order) in Path("gp.o").read_bytes()
    emulation = "elf32" + ("l" if suffix else "b") + "tsmipn32"
    run(ld, "-r", "--oformat=elf32-ntrad" + order + "mips", "gp.o", "-o", "gp-r.o")
    header("gp-r.o", order, 0x80000020)
    for abi in ("o32", "n64"):
        cpu = ("mips" if abi == "o32" else "mips64") + suffix
        run(assembler, "-target", cpu + "-unknown-elf", "-mabi=" + abi, "empty.s", "-o", "other.o")
        assert "incompatible" in run(ld, "-r", "names.o", "other.o", "-o", "mixed.o", reject=True)
        assert "incompatible" in run(ld, "-r", "-m", emulation, "other.o", "-o", "mixed.o", reject=True)
    for opt in ("-mfp32", "-mfpxx"):
        assert "fp64" in run(cc, *target, opt, "-c", "callee.x", "-o", "bad.o", reject=True)
    # Six doubles live across a call use all the even callee saves.
    run(cc, *target, "-g", "-O2", "-fPIC", "-S", "saves.x", "-o", "saves.s")
    frame = Path("saves.s").read_text()
    saved = {int(n) for n in re.findall(r"\bsdc1\s+\$f(\d+),", frame)}
    assert saved == set(range(20, 31, 2)), frame
    offsets = {int(n): int(off) for n, off in re.findall(r"\.cfi_offset (\d+), (-?\d+)", frame)}
    for reg in [28, 31, *(32 + f for f in saved)]:
        assert offsets[reg] % 8 == 0, frame
    qemu = shutil.which("qemu-mipsn32" + suffix)
    if not qemu:
        missing.append(order)
    for flags in ([], ["-msoft-float", "-fPIC"], ["-fPIC"]):
        opts = [*target, "-O2", "-fcheck-machine-writes", *flags]
        run(cc, *opts, "-g", "-save-temps", "-c", "callee.x", "-o", "callee.o")
        header("callee.o", order, 0x80000020)
        body = Path("callee.s").read_text()
        for name in ("identity", "increment"):
            code = body.split("\n" + name + ":")[1].split(".end")[0]
            assert not re.search(r"\bsll\s+[^\n]+,\s*0\b", code), code
        first = body.split("\nfirst:")[1].split(".end")[0]
        assert not re.search(r"\bds(ll|ra|rl)32\b", first), first
        if "-msoft-float" in flags:
            flip = body.split("\nflip:")[1].split(".end")[0]
            assert re.search(r"\s+\w+\s+\$4,", flip), flip
        else:
            echo = body.split("\necho:")[1].split(".end")[0]
            for reg in ("$f14", "$f15", "$f0", "$f2"):
                assert reg in echo, echo
        run(cc, *opts, "-g", "-c", "start.x", "-o", "start.o")
        run(ld, "-r", "start.o", "callee.o", "-o", "both.o")
        if readelf:
            rel = run(readelf, "-Wr", "both.o")
            assert ".rela." in rel
            if "-fPIC" in flags:
                assert re.search(r"R_MIPS_GPREL16.*\n.*R_MIPS_SUB.*\n.*R_MIPS_HI16", rel)
                assert "R_MIPS_GOT_DISP" in rel
        run(ld, "-m", emulation, "-e", "_start", "both.o", "-o", "image")
        if qemu:
            run(qemu, "-cpu", "MIPS64R2-generic", "./image")

if missing:
    print("No n32 QEMU for", *missing)
    sys.exit(77)
