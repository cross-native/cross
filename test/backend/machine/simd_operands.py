# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import argparse
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("--cc", required=True)
parser.add_argument("--host", required=True)
parser.add_argument("--abi", choices=("sysv_abi", "ms_abi"), required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()
fixture = Path(__file__).resolve().parent
canary = fixture.parent / "abi" / "preserved_views" / "canary.S"
args.output.mkdir(parents=True, exist_ok=True)


def run(*command):
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        raise AssertionError(f"{command}\n{result.stdout}{result.stderr}")
    return result.stderr


cpuinfo = Path("/proc/cpuinfo")
features = set(cpuinfo.read_text().split()) if cpuinfo.is_file() else set()
win64 = args.abi == "ms_abi"
for isa, flags, required, width in (
    ("sse", ["-mno-avx"], set(), 128),
    ("avx", ["-mavx", "-mno-avx2"], {"avx"}, 256),
    ("avx2", ["-march=x86-64-v3", "-ffp-contract=fast"], {"avx2", "fma"}, 256),
    ("split", ["-march=x86-64-v3", "-ffp-contract=fast", "-mprefer-vector-width=128"],
     {"avx2", "fma"}, 128),
):
    obj = args.output / f"{isa}.o"
    exe = args.output / isa
    code = run(args.cc, "-target", "x86_64-unknown-linux-gnu", f"-mabi={args.abi}", "-O2",
               "-fno-register-allocation", "-fno-eval-calls", "-fcheck-machine-writes", *flags,
               "--print-machine-after=final", "-c", fixture / "simd_operands.x", "-o", obj)
    for form in (rf"x86\.packed\.reload slot\d+(?:\+\d+)?:i{width}",
                 rf"x86\.packed\.spill slot\d+(?:\+\d+)?:i{width}",
                 r"  [^\n]*x86\.packed\.move[^\n]*\n(?:  [^\n]+\n)*  (?:branch|conditional-branch)",
                 r"x86\.vphi"):
        assert re.search(form, code), f"Missing {form} in {isa}\n{code}"
    if isa in ("avx2", "split"):
        assert re.search(r"x86\.packed\.fma [^\n]+ ties\(def0=use0\)", code), code
    if win64:
        for reg in range(6, 16):
            assert re.search(rf"x86\.frame\.save [^\n]+frame\(save [^\n]+\$xmm{reg}:i128", code), code
    if required <= features:
        check_xmm = win64 and "avx2" in features
        run(args.host, "-no-pie", "-O2", f"-DTEST_MS_ABI={int(win64)}", f"-DCHECK_XMM={int(check_xmm)}",
            fixture / "simd_operands.cpp", obj, canary, "-o", exe)
        run(exe)
