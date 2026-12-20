# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import re
import subprocess
import sys


def compile_for(flags, output="-S"):
    return subprocess.check_output([sys.argv[1], *flags, "-fno-peel-loops", output,
                                    sys.argv[2], "-o", "-"], text=True)


test_arch = sys.argv[3]
for target, scan in [("x86_64-unknown-linux-gnu", r"bs[rf][lq]"),
                     ("aarch64-none-elf", "clz"),
                     ("mips-unknown-elf", "clz")]:
    if not target.startswith(test_arch):
        continue
    mips = target.startswith("mips")
    cpu = ["-march=mips32r2", "-mabi=o32"] if mips else []
    for level in ("-O2", "-O3"):
        flags = ["-target", target, *cpu, level]
        for enabled in (False, True):
            option = "-ftree-loop-distribute-patterns" if enabled else "-fno-tree-loop-distribute-patterns"
            asm = compile_for([*flags, option])
            for name in ("significant", "wide", "leading", "left", "trailing",
                         "signed_steps", "narrow", "magnitude", "observed"):
                body = asm.split("\n" + name + ":\n", 1)[1].split(".size", 1)[0]
                expected = enabled and name != "observed" and (
                    not mips or name in ("significant", "signed_steps", "narrow", "leading"))
                assert bool(re.search(r"\b" + scan + r"\b", body)) == expected, (flags, option, name, body)
        ir = compile_for([*flags, "-fwrapv"], "-emit-llvm")
        signed = ir.split('@"signed_steps"(', 1)[1].split("\n}", 1)[0]
        assert "llvm.ctlz" in signed and "icmp slt" in signed and "br i1" in signed, signed

if test_arch == "mips":
    for profile in ("vr4300-o32", "r3000-o32"):
        flags = ["-mprofile=" + profile, "-O2"]
        assert compile_for(flags) == compile_for([*flags, "-fno-tree-loop-distribute-patterns"])
