# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import re
import subprocess
import sys


def check(flags, enabled):
    ir = subprocess.check_output([sys.argv[1], *flags, "-emit-llvm", sys.argv[2], "-o", "-"],
                                 text=True)
    for name in ("last", "first", "distinct", "byte_end", "watch", "external", "short_object"):
        body = ir.split('@"' + name + '"(', 1)[1].split("\n}", 1)[0]
        loads = re.findall(r"load i64, .*?, align (\d+)", body)
        width = {"last": "4", "first": "2", "distinct": "4", "byte_end": "1"}.get(name)
        expected = [width, width] if enabled and width else []
        assert loads == expected, (flags, name, body)


test_arch = sys.argv[3]
for level in ("-O2", "-O3"):
    for target in ("aarch64-none-elf", "x86_64-unknown-linux-gnu"):
        if not target.startswith(test_arch):
            continue
        common = ["-target", target, level]
        check(common, True)
        check([*common, "-fno-tree-loop-distribute-patterns"], False)
        if target.startswith("aarch64"):
            check([*common, "-mstrict-align"], False)
    if test_arch == "mips":
        check(["-mprofile=vr4300-o32", level], False)
