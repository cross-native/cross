# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the registry, every SIMD form, decoding aliases and operand boundaries."""

import random
import re
import runpy
import shutil
import subprocess
import sys
from pathlib import Path

from arm_forms import run, compare, section


def example(rng, op, args):
    size = int(re.search(r"(\d+)$", op)[1]) if "." in op else 8
    regs = rng.sample(range(16), 3)
    parts = []
    for i, arg in enumerate(args):
        if len(arg) == 2 and arg[0] in "sdq":
            parts.append(arg[0] + str(regs[i] if arg[0] == "q" else 2 * regs[i] + rng.randrange(2)))
        elif arg == "struct":
            n = int(op[3])
            parts.append("{" + ", ".join(f"d{16+j}" for j in range(n)) + "}, [r4]!")
        elif arg == "lane":
            parts.append(f"d{rng.randrange(32)}[{rng.randrange(64 // size)}]")
        else:
            parts.append({
                "table": "{d17, d18, d19}", "zero": "#0", "rt": "r2",
                "scalar16": "d5[2]", "scalar32": "d13[1]", "left": "#3",
                "right": "#3", "full": f"#{size}", "index": "#4",
                "const": "#0xff00" if size == 64 else "#23", "float": "#1.0",
            }[arg])
    return op + " " + ", ".join(parts)


def check(assembler, out, mc):
    root = Path(__file__).resolve().parents[3]
    registry = runpy.run_path(root / "src/target/arm/generate_neon.py")
    assert (root / "model/arm_neon.xm").read_text() == "\n".join(registry["generate"]()) + "\n"
    lines = []
    for seed in range(590000, 590004):
        rng = random.Random(seed)
        lines.extend(example(rng, op, args) for op, args, *_ in registry["forms"])
    lines.extend([
        "vld1.8 {d31[7]}, [r7], r5", "vst3.16 {d19[1],d21[1],d23[1]}, [r2]",
        "vld2.32 {d24[],d26[]}, [r9]!", "vld1.16 {d4[],d5[]}, [r9]",
        "vld4.8 {d0-d3}, [r2:256]!", "vst2.8 {q6,q7}, [r4], r5",
        "vmov.32 d31[1],r4", "vmov.32 r1,d26[0]", "vmov d30,r0,r1",
        "vldr d31,[r7,#124]", "vpush {d16-d31}", "vadd.f64 d30,d17,d23",
        "vmov.i32 q8,#0x12ff", "vmov.i64 d0,#0xff00ffff00ff0000",
    ])
    attr = "--mattr=+neon,+vfp4,+fp16"
    for mode in ("arm", "thumb"):
        work = out / mode
        work.mkdir(parents=True, exist_ok=True)
        header = ".syntax unified\n.arch armv7-a\n.fpu neon-vfpv4\n." + mode + "\n.text\n"
        src = work / "all.s"
        src.write_text(header + "\n".join(lines) + "\n")
        target = ["-target", "armv7-none-eabi"]
        obj = work / "cross.o"
        expected = None
        for tool, flags in [
            ("arm-none-eabi-as", ["-march=armv7-a", "-mfpu=neon-vfpv4"]),
            (mc, ["-triple=armv7-none-eabi", attr, "-filetype=obj"]),
            (assembler, target),
        ]:
            if not tool or not shutil.which(tool):
                continue
            run(tool, *flags, src, "-o", obj)
            data = section(obj, ".text")
            if expected is not None:
                compare(lines, expected, data)
            expected = data
            print(f"{tool} checked {len(lines)} {mode} instructions")
        if assembler == "-":
            continue
        for tool, flags in [
            ("arm-none-eabi-objdump", []),
            (shutil.which("llvm-objdump") or shutil.which("llvm-objdump-21"),
             ["--triple=" + mode + "v7", attr]),
        ]:
            if not tool or not shutil.which(tool):
                continue
            listing = run(tool, "-d", "--no-show-raw-insn", *flags, obj)
            decoded = [re.split("[@;]", line)[0].strip() for line in
                       re.findall(r"^\s*[\da-f]+:\s+(.+)$", listing, re.MULTILINE)]
            assert len(decoded) == len(lines)
            src = work / (Path(tool).name + ".s")
            src.write_text(header + "\n".join(decoded) + "\n")
            dst = work / "roundtrip.o"
            run(assembler, *target, src, "-o", dst)
            compare(decoded, expected, section(dst, ".text"))
            print(f"Round-tripped {len(decoded)} words via {tool}")
        for fpu, line in [
            ("vfpv3", "vadd.i32 q0,q1,q2"), ("vfpv3-d16", "vldr d16,[r0]"),
            ("neon", "vfma.f32 q1,q2,q3"), ("neon", "vcvt.f16.f32 d2,q3"),
            ("neon", "vdup.16 q0,d1[4]"), ("neon", "vshr.s8 d2,d3,#9"),
            ("neon", "vld2.16 {d4,d7},[r1]"), ("neon", "vext.8 d1,d2,d3,#8"),
        ]:
            src = work / "invalid.s"
            src.write_text(header.replace("neon-vfpv4", fpu) + line + "\n")
            result = subprocess.run([assembler, *target, src, "-o", obj], capture_output=True)
            assert result.returncode > 0, line


if __name__ == "__main__":
    check(sys.argv[1], Path(sys.argv[2]), sys.argv[3])
