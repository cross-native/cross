# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pseudos, local ISA switches, branches, raw forms, diagnostics and flags."""
from pathlib import Path
import random
import shutil
import subprocess
import sys

assembler, peer, _ = sys.argv[1:]
gnu = "riscv64-linux-gnu-as"
if not shutil.which("llvm-objcopy") or (peer != "cross" and not shutil.which(peer)):
    sys.exit(77)
rng = random.Random(1510001)


def run(args, check=True):
    p = subprocess.run(args, capture_output=True, timeout=20)
    assert (p.returncode == 0) == check, (args, p.stderr[:1000])
    return p.stdout


def data(name):
    run(["llvm-objcopy", "-O", "binary", "-j", ".text", name, "text.bin"])
    return Path("text.bin").read_bytes()


for width in (32, 64):
    triple = f"riscv{width}-unknown-elf"
    abi = "ilp32" if width == 32 else "lp64"
    for compact in (False, True):
        arch = f"rv{width}imafd" + ("c" if compact else "") + "_zicsr_zifencei"
        flags = ["-march="+arch, "-mabi="+abi]
        cross = [assembler, "-target", triple, *flags]
        if peer == gnu:
            oracle = [peer, *flags]
        elif peer != "cross":
            oracle = [peer, "-triple="+triple, "-filetype=obj",
                      "-mattr=+m,+a,+f,+d,+zicsr,+zifencei"+(",+c" if compact else "")]
        lines = [
            "nop", "mv a0,t0", "li t0,-12", "li t1,12345", "not a2,a3", "neg a2,a3",
            "seqz a0,a0", "snez t0,t0", "sltz a0,t1", "sgtz a0,t1",
            "csrr a0,mstatus", "csrw mscratch,t4", "csrsi mstatus,8", "rdcycle t1",
            "fmv.d fa1,fa0", "fneg.s fa0,fa1", "fabs.d fa1,fa1", "frcsr a0",
            "fscsr a0", "fsflagsi 1", "fgt.s a0,fa0,fa1", "fge.d a0,fa1,fa0",
            ".option push", ".option norvc", "ret", ".option pop", "ret",
            ".insn r 0x33,0,0,a0,a1,a2", ".insn 4,0x13", ".insn i 0x13,0,t0,t1,-1",
            "addi sp,sp,-128", "lw t0,124(sp)", "sw t0,124(sp)", "addi s1,sp,240",
            "jalr zero,0(t0)", "jr ra", "ebreak", "fence", "fence.i",
        ]
        for i in range(80):
            x = f"x{rng.randrange(8,16)}"
            y = f"x{rng.randrange(8,16)}"
            n = rng.choice([-32,-21,-1,1,17,31])
            lines += [f"addi {x},{x},{n}", f"and {x},{x},{y}", f"sub {x},{x},{y}",
                      f"lw {x},{rng.randrange(32)*4}({y})", f"sw {x},{rng.randrange(32)*4}({y})"]
        Path("insn.s").write_text("\n".join(lines)+"\n")
        run(cross+["insn.s", "-o", "cross.o"])
        result = data("cross.o")
        assert (len(result) < 4*len(lines)-8) == compact
        if peer != "cross":
            run(oracle+["insn.s", "-o", "peer.o"])
            reference = data("peer.o")
            # GAS leaves the explicit jalr zero,0(t0) long. LLVM uses
            # addi in li t1,12345, where addiw has the same result.
            if compact and peer == gnu:
                reference = reference.replace(bytes.fromhex("67800200"), bytes.fromhex("8282"), 1)
            if width == 64 and peer == "llvm-mc":
                reference = reference.replace(bytes.fromhex("13039303"), bytes.fromhex("1b039303"), 1)
            mismatch = next((i for i,(a,b) in enumerate(zip(result,reference)) if a!=b), len(result))
            assert result == reference[:len(result)] and len(reference)-len(result)<4, (
                width, compact, mismatch, result[mismatch:mismatch+16].hex(), reference[mismatch:mismatch+16].hex())
        print(width, compact, len(lines))
    if peer == "cross":
        for bad in [".option pop", "addi x1,x1,2048", "c.lw s1,2(s0)", "slli a1,a1,64",
                    "c.jr x0", "lw a0,2048(a1)", "clz a0,a1", ".insn 2,0x13",
                    ".option arch, +unknown", "beq a0,a1,5"]:
            Path("bad.s").write_text(bad+"\n")
            run(cross+["bad.s","-o","bad.o"], False)
        Path("branches.s").write_text("""
            .option push
            .option arch, +zbb
            clz a0,a1
            .option pop
            beqz a0,1f
            .space 512
        1:  bne a6,a7,2f
            .space 5000
        2:  ret
        """)
        run(cross+["branches.s","-o","branches.o"])
        result = data("branches.o")
        assert result[4] & 127 == 99 and result[520] & 127 == 99 and result[524] & 127 == 111
