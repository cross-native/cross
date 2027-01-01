# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Calls below a variable-length array leave the stack pointer alone."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
CASES = {
    "riscv": ["riscv32-unknown-linux-gnu", "riscv64-unknown-linux-gnu"],
    "x86_64": ["x86_64-unknown-linux-gnu -mabi=sysv_abi", "x86_64-unknown-linux-gnu -mabi=ms_abi"],
    "aarch64": ["aarch64-unknown-linux-gnu"],
    "arm": ["armv7-none-eabi", "armv7-none-eabi -mthumb"],
    "mips": ["mips-unknown-linux-gnu -mabi=o32", "mipsel-unknown-linux-gnu", "mips64-unknown-linux-gnu -mabi=n64"],
    "powerpc": ["powerpc-unknown-linux-gnu"],
}
# Instructions that write the stack pointer.
WRITES = {
    "riscv": r"^\t(?:mv|add|addi|sub) sp,",
    "x86_64": r"^\t\w+\t.*, %rsp$", "aarch64": r"^\t\w+ sp,|\]!$|\[sp\], #",
    "arm": r"^\t(?:push|pop)|^\t(?:mov|add|sub|bic|and)s?(?:\.w)? r13,|r13!", "mips": r"^\t(?!b|s[wd]\b)\w+\t\$(?:sp|29),",
    "powerpc": r"^\t(?:mr|addi|sub|lwz) %r1,|^\tstwux? %r\d+,.*%r1\b",
}[arch]
CALL = {"riscv": r"\t(?:call|jalr) ", "x86_64": r"\tcall", "aarch64": r"\tbl ", "arm": r"\tbl ", "mips": r"\tjal", "powerpc": r"\tbl "}[arch]

for case in CASES[arch]:
    for level in ("-O0", "-O2", "-Os"):
        text = subprocess.check_output([cc, "-target", *case.split(), level, "-S", source, "-o", "-"], text=True)
        text = re.sub(r"^\t\.word\s\S+\s*# ", "\t", text, flags=re.M)
        body = {name: re.search(rf"^{name}:\n(.*?)^(?:\.end|\.size)", text, re.M | re.S)[1] for name in ("once", "often")}
        writes = {name: re.findall(WRITES, code, re.M) for name, code in body.items()}
        assert len(re.findall(CALL, body["once"])) == 1 and len(re.findall(CALL, body["often"])) == 5, (case, level, body["often"])
        # A larger frame can take one more step on entry and on exit.
        assert len(writes["once"]) >= 3 and len(writes["often"]) <= len(writes["once"]) + 2, (case, level, writes, body["often"])
