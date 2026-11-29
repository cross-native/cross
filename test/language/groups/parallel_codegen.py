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


for name, flags in {
    "functions": ["-ffunction-sections", source],
    "debug": ["-g", f"code={source}"],
}.items():
    output = work / (name + ".o")
    common = ["-c", "-save-temps", "--print-call-interfaces", *flags]
    diagnostics = compile([*common, "-j", "1"], output)
    assembly = output.with_suffix(".s").read_bytes()
    obj = output.read_bytes()
    for jobs in (["-j4"], ["-j", "0"], ["-j"]):
        assert compile([*common, *jobs], output) == diagnostics, jobs
        assert output.with_suffix(".s").read_bytes() == assembly, jobs
        assert output.read_bytes() == obj, jobs
