#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import argparse
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument("cc", type=Path)
parser.add_argument("case", choices=["x", "sysv_abi", "ms_abi", "aarch64", "mips", "mipsel"])
parser.add_argument("output", type=Path)
parser.add_argument("--baseline", action="store_true")
args = parser.parse_args()
case = args.case
out = args.output.resolve()
out.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".x")
x86 = case in ("x", "sysv_abi", "ms_abi")
arm = case == "aarch64"
triple = "x86_64-linux-gnu" if x86 else case + "-linux-gnu"
flags = ["-target", triple]
if x86:
    flags += ["-mabi=" + case]
elif arm:
    flags += ["-march=cortex-a57"]
else:
    flags += ["-march=mips32r2", "-mabi=o32"]


def run(*command):
    result = subprocess.run(command, capture_output=True, text=True, timeout=60)
    if result.returncode:
        error = (result.stderr or result.stdout).splitlines()
        raise SystemExit(f"{case}: {Path(command[0]).name} exit {result.returncode}"
                         + (f": {error[0]}" if error else ""))
    return result.stdout


def assembly(level, *extra):
    return run(args.cc, *flags, "-" + level, "-fno-eval-calls", *extra, "-S", source, "-o", "-")


def body(code, name):
    start = re.search(rf"^{name}:\s*$", code, re.M)
    assert start, name
    return re.split(rf"^[ \t]*\.(?:size|end)[ \t]+{name}\b", code[start.end():], maxsplit=1, flags=re.M)[0]


if not args.baseline:
    speed = assembly("O2")
    if x86:
        for width, suffix in ((8, "b"), (16, "w"), (32, "l"), (64, "q")):
            assert re.search(rf"\badc{suffix}\b", body(speed, f"carry{width}")), case
            assert re.search(rf"\bsbb{suffix}\b", body(speed, f"borrow{width}")), case
        v3 = assembly("O2", "-march=x86-64-v3")
        assert re.search(r"\bcrc32b\b", body(v3, "crc_castagnoli")), case
        assert ".Lcross.linear." in body(v3, "crc_ieee"), case
        staging = source.with_name("crc_staging.x")
        restricted = run(args.cc, *flags, "-O2", "-march=x86-64-v3", "-ffixed-r11",
                         "-S", staging, "-o", "-")
        assert ".Lcross.linear." in body(restricted, "update"), case
        assert not re.search(r"\bcrc32b\b", restricted), case
        assert ".Lcross.linear." in body(speed, "crc_castagnoli"), case
    if arm:
        for width in (8, 16, 32, 64):
            assert re.search(r"\badcs\b", body(speed, f"carry{width}")), case
            assert re.search(r"\bsbcs\b", body(speed, f"borrow{width}")), case
        assert re.search(r"\bcrc32b\b", body(speed, "crc_ieee")), case
        assert re.search(r"\bcrc32cb\b", body(speed, "crc_castagnoli")), case
        disabled = assembly("O2", "-mno-crc")
        assert not re.search(r"\bcrc32c?b\b", disabled), case
        assert ".Lcross.linear." in body(disabled, "crc_ieee"), case
    else:
        assert ".Lcross.linear." in body(speed, "crc_ieee"), case
    if not (x86 or arm):
        for name in ("carry32", "carry64", "borrow32", "borrow64"):
            assert re.search(r"\bsltu\b", body(speed, name)), (case, name)
    rolled = assembly("O2", "-fno-unroll-loops", "-fno-peel-loops")
    for pair in (("serial_byte", "serial_word"), ("straight_byte", "crc_normal32")):
        shared = [set(re.findall(r"\.Lcross\.linear\.[.\w]+", body(rolled, name)))
                  for name in pair]
        assert len(shared[0]) == 1 and shared[0] == shared[1], (case, shared)
    assert ".Lcross.linear." not in body(rolled, "serial_observer"), case
    disabled = assembly("O2", "-fno-optimize-crc")
    assert ".Lcross.linear." not in disabled, case
    assert not re.search(r"\bcrc32c?b\b", disabled), case
    sparse = body(speed, "sparse_linear")
    assert ".Lcross.linear." not in sparse, case
    if x86:
        assert re.search(r"\bandl[ \t]+\$8,", sparse), case
    assert not re.search(r"\b(?:adc[blwq]|adcs)\b", body(speed, "wide_input")), case
    for name in ("nonlinear_mask", "nonlinear_shift"):
        assert ".Lcross.linear." not in body(speed, name), name
        assert not re.search(r"\bcrc32c?b\b", body(speed, name)), name
    for level in ("Os", "Oz"):
        assert ".Lcross.linear." not in assembly(level), (case, level)

if x86:
    startup = """
.text
.globl _start
_start:
    andq $-16, %rsp
    subq $32, %rsp
    call test_entry
    movl %eax, %edi
    movl $60, %eax
    syscall
"""
elif arm:
    startup = """
.text
.globl _start
_start:
    bl test_entry
    mov x8, #93
    svc #0
"""
else:
    startup = """
.set noreorder
.text
.globl _start
_start:
    addiu $sp, $sp, -32
    jal test_entry
    nop
    move $a0, $v0
    addiu $v0, $zero, 4001
    syscall
"""
mc = shutil.which("llvm-mc")
linker = shutil.which("ld.lld")
native = x86 and platform.system() == "Linux" and platform.machine() in ("x86_64", "AMD64")
emulator = [] if native else [shutil.which("qemu-" + ("x86_64" if x86 else case))]
if not mc or not linker or (emulator and not emulator[0]):
    print(f"{case}: runtime tools unavailable")
    sys.exit(77)
if arm:
    emulator += ["-cpu", "cortex-a57"]
if not (x86 or arm):
    emulator += ["-cpu", "24Kf"]
boot = out / "start.s"
boot.write_text(startup)
run(mc, "--triple=" + triple, "--filetype=obj", boot, "-o", out / "start.o")
runtime_cases = [("O2", ()), ("O3", ()), ("Os", ()), ("Oz", ())]
if x86:
    runtime_cases.append(("O2", ("-fno-machine-dce", "-fno-peephole2")))
if arm:
    runtime_cases.append(("O2", ("-mno-crc",)))
if native and "sse4_2" in Path("/proc/cpuinfo").read_text():
    runtime_cases.append(("O2", ("-msse4.2",)))
for level, extra in runtime_cases:
    stem = "-".join((level, *(flag[2:] for flag in extra)))
    obj, executable = out / (stem + ".o"), out / stem
    run(args.cc, *flags, "-" + level, "-fno-eval-calls", *extra, "-c", source, "-o", obj)
    run(linker, "-static", "-e", "_start", out / "start.o", obj, "-o", executable)
    run(*emulator, executable)
print(f"{case}: {len(runtime_cases)} runtime configurations passed")
