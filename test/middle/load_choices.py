# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Load only from the chosen input. A volatile read keeps its branch."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
flags, select, load = {
    "x86_64": (["-target", "x86_64-unknown-linux-gnu"], r"\bcmov", r"\bmovl\s+[^,]*\("),
    "aarch64": (["-target", "aarch64-none-elf"], r"\bcsel ", r"\bldr w"),
    "mips": (["-mprofile=vr4300-o32"], r"\bmov[zn]", r"\blw\s"),
    "powerpc": (["-target", "powerpc-unknown-linux-gnu"], r"\bisel ", r"\blwz "),
}[arch]


def compile_with(*options):
    return subprocess.check_output([cc, *flags, *options, "-S", source, "-o", "-"], text=True)


def body(text, name):
    return re.search(rf"^{name}:\n(.*?)^\.(?:end|size) {name}\b", text, re.M | re.S)[1]


text = compile_with("-O2")
assert len(re.findall(load, body(text, "device"))) == 2, body(text, "device")
if arch in ("x86_64", "aarch64"):
    for name in ("pick", "field", "element", "product", "real"):
        code = body(text, name)
        assert len(re.findall(select, code)) == 1, (name, code)
    assert len(re.findall(load, body(text, "pick"))) == 1, body(text, "pick")
    for disabled in ("-fno-tree-sink", "-fno-if-conversion"):
        control = body(compile_with("-O2", disabled), "pick")
        assert len(re.findall(load, control)) == 2, control
else:
    assert len(re.findall(load, body(text, "pick"))) == 2, body(text, "pick")
    small = body(compile_with("-Oz"), "pick")
    assert len(re.findall(load, small)) == 1, small
