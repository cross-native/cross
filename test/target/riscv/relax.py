# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fixed-address text comparison, debug, size changes, placement, veneers."""
from pathlib import Path
import shutil
import subprocess
import sys

assembler, linker, case, _ = sys.argv[1:]
gnu = "riscv64-linux-gnu-ld"
required = ["llvm-objcopy", "llvm-nm", "llvm-readelf", "llvm-dwarfdump"]
if case == "contents":
    required.append(gnu)
if case == "far":
    required.append("qemu-riscv64")
if any(not shutil.which(t) for t in required):
    sys.exit(77)


def run(*args, good=True):
    p = subprocess.run(args, capture_output=True, timeout=20)
    assert (p.returncode == 0) == good, (args, p.returncode, p.stderr[:900], p.stdout[:900])
    return p.stdout.decode()


def assemble(source, name="code", abi="lp64", opts=()):
    Path(name+".s").write_text(source)
    run(assembler, "-target", "riscv64-unknown-elf", "-march=rv64gc", "-mabi="+abi,
        *opts, "-o", name+".o", name+".s")


def contents(name, section):
    run("llvm-objcopy", "-O", "binary", "-j", section, name, "bytes")
    return Path("bytes").read_bytes()


def symbols(name):
    return {fields[2]: int(fields[0],16) for line in run("llvm-nm", name).splitlines()
            if len(fields := line.split()) == 3}


if case == "contents":
    assemble("""
        .text
        .globl _start
        .type _start,@function
    _start:
        call fn
    after:
        li a7,93
        ecall
        .p2align 4
    fn:
        li a0,0
        ret
    last:
        .size _start,.-_start
        .data
        .word after-_start
        .word fn-_start
        .uleb128 last-_start
        .byte after-_start
    """)
    metadata = run("llvm-readelf", "-r", "-s", "-A", "code.o")
    for name in ("ALIGN", "RELAX", "ADD32", "SUB32", "SET_ULEB128", "SUB_ULEB128", "ADD8", "SUB8"):
        assert "R_RISCV_"+name in metadata, name
    Path("layout.ld").write_text("""ENTRY(_start)
    SECTIONS { .text 0x11000 : { *(.text) } .data 0x12000 : { *(.data) } }
    """)
    for opt, length in (("--relax", 4), ("--no-relax", 8)):
        for tool, output in ((linker, "ours"), (gnu, "ref")):
            run(tool, opt, "-T", "layout.ld", "-o", output, "code.o")
        for section in (".text", ".data"):
            a, b = contents("ours",section), contents("ref",section)
            assert a == b, (opt, section, a.hex(), b.hex())
        sym = symbols("ours")
        assert sym["fn"] % 16 == 0 and sym["after"] - sym["_start"] == length, sym
        assert contents("ours",".data")[:4] == length.to_bytes(4,"little")
    run(linker, "--print-cache-map=map", "-o", "first", "code.o")
    run(linker, "--cache-map=map", "-o", "second", "code.o")
    assert contents("first",".text") == contents("second",".text")
elif case == "debug":
    assemble("""
        .globl _start
        .type _start,@function
    _start:
        .cfi_startproc
        addi sp,sp,-16
        .cfi_def_cfa_offset 16
        sd ra,8(sp)
        .cfi_offset ra,-8
        call fn
        ld ra,8(sp)
        .cfi_restore ra
        addi sp,sp,16
        .cfi_def_cfa_offset 0
        ret
        .cfi_endproc
        .size _start,.-_start
    fn:
        ret
    """, opts=["-g"])
    run(linker, "--eh-frame-hdr", "-o", "linked", "code.o")
    run("llvm-dwarfdump", "--verify", "linked")
    assert "DW_CFA_advance_loc" in run("llvm-dwarfdump", "--eh-frame", "linked")
    assert "R_RISCV_SET6" in run("llvm-readelf","-r","code.o")
elif case == "far":
    assemble("""
        .globl _start
    _start:
        call far
        li a7,93
        ecall
        .section .distant,"ax",@progbits
    far:
        li a0,0
        ret
    """)
    Path("far.ld").write_text("""ENTRY(_start)
    PHDRS { a PT_LOAD FLAGS(5); b PT_LOAD FLAGS(5); }
    SECTIONS { .text 0x11000 : { *(.text) } :a .distant 0x100010000 : { *(.distant) } :b }
    """)
    run(linker,"-T","far.ld","-o","linked","code.o")
    run("qemu-riscv64","linked")
elif case == "icf":
    assemble("""
        .globl _start
    _start:
        call first
        call second
        ret
        .section .text.first,"ax",@progbits
        .type first,@function
    first:
        ret
        .size first,.-first
        .section .text.second,"ax",@progbits
        .type second,@function
    second:
        ret
        .size second,.-second
    """)
    for mode in ("none", "safe", "all"):
        run(linker,"--gc-sections","--icf="+mode,"-o","linked","code.o")
        sym = symbols("linked")
        assert (sym["first"] == sym["second"]) == (mode != "none"), sym
elif case == "image":
    assemble(".globl _start\n_start: call fn\nfn: ret\n")
    Path("rom.ld").write_text("""image rom [[format(binary)]] (.v = 0x4000, .p = 0) {
        code { *(.text) };
    }""")
    run(linker, "-T", "rom.ld", "-o", "rom=image.bin", "code.o")
    assert len(Path("image.bin").read_bytes()) == 6
    assemble("ret\n", "hard", abi="lp64d")
    run(linker,"-o","bad","hard.o","code.o",good=False)
