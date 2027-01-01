# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""PLT, ordinary GOT slots, initial-exec TLS and local-exec TLS."""
import pathlib
import shutil
import subprocess
import sys

cc, assembler, linker, _ = sys.argv[1:]
gnu = "riscv64-linux-gnu-ld"
qemu = "qemu-riscv64"
if not shutil.which(gnu) or not shutil.which(qemu):
    sys.exit(77)
prefix = pathlib.Path(shutil.which(gnu)).resolve().parents[1]
loader = "ld-linux-riscv64-lp64d.so.1"
roots = [prefix/"riscv64-linux-gnu", prefix.parent, pathlib.Path("/usr/riscv64-linux-gnu")]
root = next((p for p in roots if (p/"lib"/loader).is_file()), None)
if not root:
    print("missing RISC-V loader")
    sys.exit(77)


def run(*args):
    p = subprocess.run(args, capture_output=True, timeout=20)
    assert not p.returncode, (args, p.returncode, p.stderr[:1000])


def assemble(name, source):
    pathlib.Path(name+".s").write_text(source)
    run(assembler, "-target", "riscv64-unknown-linux-gnu", "-march=rv64gc", "-mabi=lp64d",
        "-o", name+".o", name+".s")


main = """
    .globl _start
_start:
    call sum@plt
    mv s0,a0
    call sum@plt
    add a0,a0,s0
    lui t0,%tprel_hi(own)
    add t0,t0,tp,%tprel_add(own)
    lw t0,%tprel_lo(own)(t0)
    sub s0,a0,t0
.Ldesc:
    auipc a0,%tlsdesc_hi(own)
    ld a1,%tlsdesc_load_lo(.Ldesc)(a0)
    addi a0,a0,%tlsdesc_add_lo(.Ldesc)
    jalr t0,a1,%tlsdesc_call(.Ldesc)
    add a0,a0,tp
    lw a0,0(a0)
    addi a0,a0,-42
    or a0,a0,s0
    li a7,93
    ecall
    .section .tdata,"awT",@progbits
    .type own,@tls_object
own: .word 42
"""
assemble("main", main)
# BFD can retain a TLSDESC runtime relocation which older Linux
# loaders cannot resolve. Test that lowering on the Cross link.
assemble("le", main[:main.index(".Ldesc:")] + "mv a0,s0\n" + main[main.index("    li a7,93"):])
assemble("lib", """
    .globl sum
    .type sum,@function
sum:
    .option pic
    la a0,item
    lw a0,0(a0)
    la.tls.ie t1,value
    add t1,t1,tp
    lw t1,0(t1)
    add a0,a0,t1
    ret
    .data
    .globl item
    .type item,@object
item: .word 9
    .section .tdata,"awT",@progbits
    .globl value
    .type value,@tls_object
value: .word 12
""")
for make_lib, make_main in [(linker, linker), (gnu, linker), (linker, gnu)]:
    run(make_lib, "-shared", "-o", "libexample.so", "lib.o")
    # A bare BFD link defaults to /lib/ld.so.1 without the GCC specs.
    interp = ["--dynamic-linker", "/lib/"+loader] if make_main == gnu else []
    run(make_main, *interp, "-o", "main", "le.o" if make_main == gnu else "main.o", "-L.", "-lexample")
    run(qemu, "-L", root, "-E", "LD_LIBRARY_PATH=.", "main")
    run(qemu, "-L", root, "-E", "LD_LIBRARY_PATH=.", "-E", "LD_BIND_NOW=1", "main")

# Check compiler output with the same loader, including the local alias
# of a default-visible TLS definition and an interposable data address.
src = pathlib.Path(__file__).resolve().parent
flags = ["-target", "riscv64-unknown-linux-gnu", "-march=rv64gc", "-O2", "-fcheck-machine-writes"]
assemble("start", ".globl _start\n_start:\n call run\n li a7,93\n ecall\n")
for pic in ("-fPIC", "-fpic"):
    run(cc, *flags, pic, "-c", src / "pic.x", "-o", "lib.o")
    run(linker, "-shared", "-o", "libexample.so", "lib.o")
    run(cc, *flags, "-fpie", "-c", src / "pie.x", "-o", "pie.o")
    run(linker, "-pie", "-o", "main", "start.o", "pie.o", "-L.", "-lexample")
    run(qemu, "-L", root, "-E", "LD_LIBRARY_PATH=.", "main")
