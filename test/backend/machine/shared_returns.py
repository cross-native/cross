#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import argparse
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("--cc", required=True)
parser.add_argument("--cxx", required=True)
parser.add_argument("--abi", choices=("sysv_abi", "ms_abi"), required=True)
parser.add_argument("--level", choices=("Os", "Oz"), required=True)
parser.add_argument("--output", type=Path, required=True)
args = parser.parse_args()

args.output.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_name("shared_returns.x")
runner = source.with_suffix(".cpp")
flags = [f"-{args.level}", "-target", "x86_64-unknown-linux-gnu", f"-mabi={args.abi}",
         "-g", "-funwind-tables", "-fno-tree-tail-merge"]

for variant, returns in (("-fcrossjumping", 1), ("-fno-crossjumping", 3)):
    assembly = subprocess.check_output([args.cc, "-S", *flags, variant, source, "-o", "-"], text=True)
    assert len(re.findall(r"^\s+retq\s*$", assembly, re.M)) == returns, assembly
    assert len(re.findall(r"^\s+popq\s+%r12\s*$", assembly, re.M)) == returns, assembly
    obj = args.output / f"{variant}.o"
    exe = args.output / f"{variant}.test"
    subprocess.run([args.cc, "-c", *flags, variant, source, "-o", obj], check=True)
    subprocess.run([args.cxx, f"-DWIN_ABI={int(args.abi == 'ms_abi')}", runner, obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)
