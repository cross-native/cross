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
         "-Oz", "-fno-eval-calls"]


def run(*command):
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        raise AssertionError(f"{command}\n{result.stdout}{result.stderr}")
    return result


def select(name, *extra):
    result = run(args.cc, *flags, *extra, "-S",
                 "--print-machine-after=select-fixed-scalar-operands,resolve-fixed-scalar-memory",
                 fixture / "fixed_operands.x", "-o", args.output / (name + ".s"))
    (args.output / (name + ".selected")).write_text(result.stderr)
    before, after = result.stderr.split("# Machine IR after resolve-fixed-scalar-memory")
    return before, after


def require(text, pattern):
    if not re.search(pattern, text):
        raise AssertionError(f"Missing {pattern!r} in selected Machine IR\n{text}")


before, after = select("legacy", "-march=x86-64")
for operation in ("div", "idiv"):
    require(before, rf"\$rax:i64, \$rdx:i64 = x86\.{operation} "
            r"[^\n]*uses\(%\d+:i64, \$rax:i64, \$rdx:i64\) "
            r"clobbers\(\$flags:i64\) ties\(def0=use1, def1=use2\)")
for operation in ("mul.wide", "imul.wide"):
    require(before, rf"\$rax:i64, \$rdx:i64 = x86\.{re.escape(operation)} "
            r"[^\n]*uses\(%\d+:i64, \$rax:i64\) "
            r"clobbers\(\$flags:i64\) ties\(def0=use1\)")
require(before, r"\$rdx:i64 = x86\.dividend\.sign.*\$rax:i64")
require(before, r"\$rdx:i64 = x86\.dividend\.zero.*clobbers")
require(before, r"x86\.shl .*\$cl:i8.*ties\(def0=use0\)")
require(before, r"x86\.shr\.u .*\$cl:i8.*ties\(def0=use0\)")
require(before, r"x86\.cld clobbers\(\$flags:i64\)")
require(before, r"\$rdi:i64, \$rcx:i64, \$rsi:i64 = x86\.rep\.movsb "
        r"[^\n]*uses\(\$rdi:i64, \$rsi:i64, \$rcx:i64, \$flags:i64\) "
        r"ties\(def0=use0, def1=use2, def2=use1\) load store")
require(before, r"\$rdi:i64, \$rcx:i64 = x86\.rep\.stosb "
        r"[^\n]*uses\(\$rdi:i64, \$al:i8, \$rcx:i64, \$flags:i64\) "
        r"ties\(def0=use0, def1=use2\) store")

if args.abi == "ms_abi":
    legacy = (args.output / "legacy.s").read_text()
    for reg in ("%rdi", "%rsi"):
        require(legacy, rf"movq\s+{reg}, \d+\(%rsp\)|pushq\s+{reg}")
        require(legacy, rf"movq\s+\d+\(%rsp\), {reg}|popq\s+{reg}")

_, memory = select("homes", "-march=x86-64", "-fno-register-allocation")
require(memory, r"x86\.div slot\d+.* load")
require(memory, r"x86\.idiv slot\d+.* load")
require(memory, r"x86\.mul\.wide slot\d+.* load")
require(memory, r"x86\.imul\.wide slot\d+.* load")
bmi, _ = select("bmi2", "-march=x86-64-v3")
require(bmi, r"x86\.shlx ")
require(bmi, r"x86\.shrx ")

# Both product halves survive the inline fill and copy loops. The crowded
# edge should save each product once instead of displacing a loop induction.
for level in ("-O2", "-O3"):
    args_speed = [flag for flag in flags if flag != "-Oz"] + [level, "-g"]
    selected = run(args.cc, *args_speed, "-S", "--print-machine-after=split-wide-register-pairs",
                   fixture / "fixed_operands.x", "-o", args.output / (level + ".s"))
    for operation in ("widening.multiply", "widening.multiply.s"):
        require(selected.stderr, rf"%\d+:i128 = x86\.{re.escape(operation)} ")

for name, extra in (("pressure", []), ("pressure-homes", ["-fno-register-allocation"]),
                    ("speed-O2", ["-O2", "-g"]), ("speed-O3", ["-O3", "-g"])):
    obj = args.output / (name + ".o")
    exe = args.output / name
    run(args.cc, *flags, "-march=x86-64", *extra, "-c", fixture / "fixed_operands.x", "-o", obj)
    run(args.host, "-std=c++20", "-O2", f"-DTEST_MS_ABI={int(args.abi == 'ms_abi')}",
        fixture / "fixed_operands.cpp", obj, "-o", exe)
    run(exe)
