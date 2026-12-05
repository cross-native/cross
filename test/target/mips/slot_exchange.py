# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import re
import subprocess
import sys

cc, source = sys.argv[1:]


def compile_with(*flags):
    return subprocess.check_output([cc, "-S", "-O2", "-mprofile=vr4300-o32",
                                    *flags, source, "-o", "-"], text=True)


def check(assembly, name, pattern):
    body = assembly.split(f"\n{name}:\n", 1)[1].split(f".end {name}", 1)[0]
    if not re.search(pattern, body):
        raise AssertionError(f"{name} failed instruction check\n{body}")


ordinary = compile_with("-mno-branch-likely")
load = r"\tlw\t(\$\w+),0\(\$a0\)\n"
branch = r"\tbeq\t\1,\$zero,[^\n]+\n"
check(ordinary, "sum_samples", load + r"\taddu\t[^\n]+\n" + branch + r"\taddu\t(\$\w+),\2,\1\n")
check(ordinary, "mark_equal", load + r"\tsll\t[^\n]+\n\txor\t(\$\w+),\1,[^\n]+\n"
      r"\tsltiu\t\2,\2,1\n\tbeq\t\2,\$zero,[^\n]+\n\taddu\t(\$\w+),\3,\1\n")
check(ordinary, "reread", load + branch + r"\taddu\t\1,")
check(ordinary, "adjusted_sum", load + branch + r"\taddu\t(\$\w+),[^\n]+\n[^\n]+:\n\taddu\t\1,\1,\2")
check(ordinary, "alias_join", load + branch + r"\tsll\t[^\n]+\n(?:[^\n]+\n){1,8}[^\n]+:\n\tlw\t")
check(ordinary, "reserved", load + branch + r"\tsll\t")
check(compile_with("-mno-branch-likely", "-fno-schedule-insns2"), "sum_samples",
      load + branch + r"\taddu\t")
check(compile_with(), "mark_equal", load + r"\txor\t(\$\w+),\1,[^\n]+\n\tsltiu\t\2,\2,1\n"
      r"\tbeql\t\2,\$zero,[^\n]+\n\taddu\t")
