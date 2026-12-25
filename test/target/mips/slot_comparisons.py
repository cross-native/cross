# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check the issued word, including when the condition is in a fixed GPR."""

import re
import subprocess
import sys

cc, source = sys.argv[1:]


def check(target, cpu, mode):
    flags = ["-target", target, "-march=" + cpu, "-mabi=o32", "-O2",
             "-fno-eval-calls", "-fno-if-conversion", mode]
    asm = subprocess.check_output([cc, "-S", *flags, source, "-o", "-"], text=True)

    def expect(name, pattern):
        body = asm.split(f"\n{name}:\n")[1].split(f".end {name}")[0]
        if not re.search(pattern, body):
            raise AssertionError(f"{flags} {name}\n{body}")

    branch = r"\tb(?:eq|ne)l?\t[^\n]+\n"
    if mode == "-fno-delayed-branch":
        expect("chain", branch + r"\tnop\n")
        expect("guarded", branch + r"\tnop\n")
        return

    guard = r"\tbne" + ("l" if mode == "-mbranch-likely" else "") + r"\t\$a0,\$zero,[^\n]+\n"
    for name, word in (("reg_s", "slt"), ("reg_u", "sltu"),
                       ("imm_s", "slti"), ("imm_u", "sltiu")):
        expect(name, guard + rf"\t{word}\t\$at,\$a1,")
    # The first branch reads the old condition before its slot writes the next.
    expect("chain", r"\tslt\t\$at,[^\n]+\n\tbeq\t\$at,[^\n]+\n\tsltiu\t\$at,\$a2,113\n")
    expect("split", guard + r"\tsltu\t\$v0,\$a1,\$a2\n")
    # The load result in v0 must survive on the bypass edge.
    expect("other_edge", r"\tlw\t\$v0,[^\n]+\n" + branch + r"\tnop\n")
    expect("guarded", guard + r"\tsll\t\$\w+,\$a1,2\n")
    expect("wide_sum", branch + r"\taddiu\t\$\w+,\$a1,7\n")
    if mode == "-mbranch-likely":
        # The later branch would put the load just before a consumer.
        expect("incoming", r"\tbnel\t[^\n]+\n\tlbu\t\$\w+,4\(\$a0\)\n")
    if cpu == "r3000":
        expect("limit", r"\tlw\t(\$\w+),[^\n]+\n" + branch + r"\tsltu\t\$at,\1,\$a2\n")


for arch in ("mips-unknown-elf", "mipsel-unknown-elf"):
    for isa in ("vr4300", "r3000", "mips32r2"):
        check(arch, isa, "-mno-branch-likely")
        check(arch, isa, "-fno-delayed-branch")
        if isa != "r3000":
            check(arch, isa, "-mbranch-likely")
