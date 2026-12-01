# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import subprocess
import sys
from pathlib import Path


cc, target, work = sys.argv[1:]
work = Path(work)
work.mkdir(parents=True, exist_ok=True)
source = Path(__file__).resolve().with_suffix(".x")
target_flags = ["-mprofile=vr4300-o32"] if target == "mips" else [
    "-target", {"aarch64": "aarch64-none-elf", "x86_64": "x86_64-unknown-linux-gnu"}[target]
]


def compile(flags, output):
    result = subprocess.run(
        [cc, *target_flags, "-O2", "-fno-eval-calls", *flags, "-o", output],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False,
    )
    if result.returncode:
        raise SystemExit(result.stderr.decode(errors="replace"))
    return result.stderr


# Functions in a shared section draw on their unit's literal pool in source
# order, while the rest of the group is emitted in parallel.
units = []
for unit, offset in (("left", 1), ("right", 2)):
    units.append(work / f"{unit}.x")
    units[-1].write_text(
        f'[[noinline, section(".text_shared")]] global f64 {unit}_scale(in f64 x) {{ return x * 1.1f64; }}\n'
        f'[[noinline]] global f64 {unit}_plain(in f64 x) {{ return x - 2.2f64; }}\n'
        f'[[noinline, section(".text_shared")]] global u32 {unit}_count(in u32 x) {{ return x + 9u32; }}\n'
        f'[[noinline, section(".text_shared")]] global f64 {unit}_shift(in f64 x) {{ return x + 1.1f64 + {offset}.3f64; }}\n')

for name, flags in {
    "functions": ["-ffunction-sections", source],
    "debug": ["-g", f"code={source}"],
    "sections": ["-Os", "-ffunction-sections", *units],
}.items():
    output = work / (name + ".o")
    common = ["-c", "-save-temps", "--print-call-interfaces", *flags]
    diagnostics = compile([*common, "-j", "1"], output)
    assembly = output.with_suffix(".s").read_bytes()
    obj = output.read_bytes()
    if name == "sections" and target == "mips":
        # Each unit's shift reuses its scale's pooled constant.
        assert assembly.count(b"%hi(.Lcross.mips.0_0.float.0)") == 2, assembly
        assert assembly.count(b"%hi(.Lcross.mips.1_0.float.0)") == 2, assembly
    for jobs in (["-j4"], ["-j", "0"], ["-j"]):
        assert compile([*common, *jobs], output) == diagnostics, jobs
        assert output.with_suffix(".s").read_bytes() == assembly, jobs
        assert output.read_bytes() == obj, jobs
