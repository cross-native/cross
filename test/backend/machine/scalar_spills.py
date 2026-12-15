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
args.output.mkdir(parents=True, exist_ok=True)
flags = ["-target", "x86_64-unknown-linux-gnu", f"-mabi={args.abi}",
         "-O2", "-g", "-fno-eval-calls"]


def run(*command):
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        raise AssertionError(f"{command}\n{result.stdout}{result.stderr}")
    return result.stderr


def pressure(name, *extra):
    obj = args.output / (name + ".o")
    exe = args.output / name
    code = run(args.cc, *flags, *extra, "--print-machine-after=final",
               "-c", fixture / "scalar_spills.x", "-o", obj)
    run(args.host, "-std=c++20", "-O2", f"-DTEST_MS_ABI={int(args.abi == 'ms_abi')}",
        f"-DTEST_CONTRACT={int('-ffp-contract=fast' in extra)}",
        fixture / "scalar_spills.cpp", obj, "-o", exe)
    run(exe)
    (args.output / (name + ".machine")).write_text(code)
    return code


allocated = pressure("allocated")
# At speed a cold home frees a preserved register for the loop.
# Size allocation still exercises simultaneous saves in both banks.
for code, integer_save in ((allocated, False), (pressure("size", "-Os"), True)):
    before, after = re.split(r"\n[^\n]*\bcall\b[^\n]*scalar_spill_clobber[^\n]*\n", code, maxsplit=1)
    saves = re.findall(r"x86\.spill\.save (slot\d+:i64), (\$\w+:i64) store", before)
    if (not any(reg.startswith("$xmm") for _, reg in saves) or
            any(not reg.startswith("$xmm") for _, reg in saves) != integer_save):
        raise AssertionError(f"Unexpected caller saves for integer_save={integer_save}\n{code}")
    for slot, reg in saves:
        if f"{reg} = x86.spill.restore {slot} load" not in after:
            raise AssertionError(f"Missing restore of {reg} from {slot}\n{code}")

if not (re.search(r"  \$xmm\d+:i64 = x86\.phi\.move \$xmm\d+", allocated) and
        re.search(r"x86\.phi\.(?:move|exchange|bits) \$r", allocated)):
    raise AssertionError(f"Expected GPR and SSE moves in the laid-out edge code\n{allocated}")

spilled = pressure("spilled", "-fno-register-allocation")
if not re.search(r"\$rax:i64 = x86\.spill\.restore slot\d+:i64[^\n]*\n"
                 r"  \$rcx:i64 = x86\.spill\.restore slot\d+:i64[^\n]*\n"
                 r"  \$r10:i64 = x86\.spill\.restore slot\d+:i64[^\n]*\n"
                 r"  x86\.scalar\.indexed\.store \$rax:i64, \$rcx:i64, \$r10:i64",
                 spilled):
    raise AssertionError(f"Expected explicit base, index and data reloads\n{spilled}")
# The spilled base and index can feed a single memory-indirect jump.
jump_inputs = (r"\$rax:i64 = x86\.spill\.restore slot\d+:i64[^\n]*\n"
               r"  \$rcx:i64 = x86\.spill\.restore slot\d+:i64[^\n]*\n")
if not re.search(jump_inputs + r"  x86\.layout\.jmp\.indirect \$rax:i64, \$rcx:i64, 8:u64 load", spilled):
    raise AssertionError(f"Expected an indexed computed goto after two reloads\n{spilled}")

unfolded = pressure("unfolded", "-fno-register-allocation", "-fno-fold-memory-operands")
if not re.search(jump_inputs + r"  \$rax:i64 = x86\.scalar\.indexed\.load \$rax:i64, \$rcx:i64, 8:u64 load\n"
                 r"  x86\.layout\.jmp\.indirect \$rax:i64 side-effects", unfolded):
    raise AssertionError(f"Expected a separate target load and register jump\n{unfolded}")

for form in (r"x86\.scalar\.cmov[ql]", r"x86\.scalar\.setcc \$dl:i8 .*flags\.notparity",
             r"x86\.(?:scalar|simd)\.movs[bw][lq]", r"x86\.simd\.cvtsd2ss", r"x86\.scalar\.cmpltsd",
             r"x86\.simd\.cvtsi2sdq \$rax:i64, \$xmm0:i64",
             r"x86\.simd\.cvttsd2siq \$xmm0:i64, \$rax:i64"):
    if not re.search(form, spilled):
        raise AssertionError(f"Expected selected form {form} in spilled.machine")

cpuinfo = Path("/proc/cpuinfo")
if cpuinfo.is_file() and {"avx2", "fma"} <= set(cpuinfo.read_text().split()):
    contracted = pressure("contracted", "-fno-register-allocation",
                          "-march=x86-64-v3", "-ffp-contract=fast")
    if not re.search(r"x86\.scalar\.vfmadd132sd \$xmm2:i64, \$xmm1:i64, \$xmm0:i64", contracted):
        raise AssertionError("Expected explicit FMA operands in contracted.machine")
