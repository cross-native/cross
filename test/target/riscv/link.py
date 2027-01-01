# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise both ELF classes with foreign producers and consumers."""
import pathlib
import shutil
import subprocess
import sys

assembler, linker, producer, mode, _ = sys.argv[1:]
gnu = "riscv64-linux-gnu-"
compiler = {"gcc": gnu+"gcc", "clang": "clang"}.get(producer)
needed = [gnu+"ld", "llvm-dwarfdump", "qemu-riscv32", "qemu-riscv64"]
if compiler:
    needed.append(compiler)
if missing := [t for t in needed if not shutil.which(t)]:
    print("missing", missing)
    sys.exit(77)


def run(*args):
    proc = subprocess.run(args, capture_output=True, timeout=20)
    if proc.returncode:
        raise AssertionError((args, proc.returncode, proc.stderr.decode()[:1200], proc.stdout.decode()[:600]))
    return proc.stdout


start = """
    .text
    .globl _start
    .type _start,@function
_start:
    .option push
    .option norelax
    la gp, __global_pointer$
    .option pop
    li a0, 8
    call compute
    addi a0,a0,-42
    bnez a0, .Lexit
    li a0,1
    lla a1,message
    li a2,6
    li a7,64
    ecall
    li a0,0
.Lexit:
    li a7,93
    ecall
    .size _start,.-_start
    .section .rodata
message:
    .ascii "hello\\n"
"""
body = """
    .text
    .globl compute
    .type compute,@function
compute:
    lui t0,%hi(g)
    lw t0,%lo(g)(t0)
    add a0,a0,t0
    ret
    .size compute,.-compute
    .section .sdata,"aw",@progbits
g:  .word 34
"""
c_source = """
volatile int g = 34;
__attribute__((noinline)) int helper(int x) { return x + g; }
int compute(int x) { return helper(x + 1) - 1; }
int dead(int x) { return 9 * x; }
"""
pathlib.Path("start.s").write_text(start)
pathlib.Path("body.s").write_text(body)
pathlib.Path("body.c").write_text(c_source)
for width in (32, 64):
    triple = f"riscv{width}-unknown-elf"
    flags = [f"-march=rv{width}imac", "-mabi="+("ilp32" if width == 32 else "lp64")]
    target = ["-target", triple]
    cross = [assembler, *target, *flags]
    relax = "--"+mode
    if mode == "no-relax":
        flags.append("-mno-relax")
        cross.append("-mno-relax")
    run(*cross, "start.s", "-o", "start.o")
    if compiler:
        run(compiler, *(target if producer == "clang" else []), *flags, "-O2", "-g", "-ffreestanding",
            "-fno-pic", "-fno-pie", "-ffunction-sections", "-fasynchronous-unwind-tables",
            "-c", "body.c", "-o", "body.o")
    else:
        run(*cross, "body.s", "-o", "body.o")
    emulation = ["-m", f"elf{width}lriscv"]
    inputs = ["start.o", "body.o"]
    run(gnu+"ld", *emulation, relax, "-o", "reference", *inputs)
    emulator = f"qemu-riscv{width}"
    expected = run(emulator, "reference")
    assert expected == b"hello\n"
    run(linker, *emulation, relax, "-o", "linked", *inputs)
    assert run(emulator, "linked") == expected
    if compiler:
        run("llvm-dwarfdump", "--verify", "linked")
    run(linker, "-r", "-o", "combined.o", *inputs)
    run(linker, "--gc-sections", relax, "-o", "partial", "combined.o")
    assert run(emulator, "partial") == expected
    run(gnu+"ld", *emulation, relax, "-o", "partial-gnu", "combined.o")
    assert run(emulator, "partial-gnu") == expected
    if compiler:
        run(compiler, *(target + ["-fno-addrsig"] if producer == "clang" else []), *flags,
            "-O2", "-ffreestanding", "-fno-pic", "-fno-pie", "-S", "body.c", "-o", "foreign.s")
        run(*cross, "foreign.s", "-o", "reassembled.o")
        run(gnu+"ld", *emulation, relax, "-o", "reassembled", "start.o", "reassembled.o")
        assert run(emulator, "reassembled") == expected
    print(width, producer, mode)
