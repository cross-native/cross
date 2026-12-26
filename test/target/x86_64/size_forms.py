# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Execute compact register and argument forms against an independent caller."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, output = sys.argv[1:]
directory = Path(output)
directory.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".x")


def body(code, name):
    return code.split(f"\n{name}:\n", 1)[1].split(f"\n.size {name},", 1)[0]


for level in ("-Os", "-Oz"):
    args = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", level,
            "-fcheck-machine-writes", source]
    text = subprocess.check_output([*args, "-S", "-o", "-"], text=True)
    assert "xchgl" in body(text, "low_mask"), text
    assert "xchgq" in body(text, "last_arg"), text
    assert "xchg" not in body(text, "keep_both"), text
    assert re.search(r"pushq\s+\$-2\n\s+popq\s+%rsi", body(text, "negative_call")), text
    assert "pushq" not in body(text, "zero_extended"), text
    assert body(text, "choose_error").count("error_code@TPOFF") == 1, text
    obj = directory / (level[1:] + ".o")
    exe = obj.with_suffix("")
    subprocess.run([*args, "-g", "-c", "-o", obj], check=True)
    subprocess.run([cxx, "-no-pie", source.with_suffix(".cpp"), obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)
