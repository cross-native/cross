# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A record in two result registers needs no temporary between them and memory."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
flags, copies = {
    # A pair of words moves at once; a vector or a second store is a copy.
    "aarch64": (["-target", "aarch64-unknown-linux-gnu", "-mabi=aapcs64"],
                r"\b(?:ldr|ldp|str|stp)\s+q\d"),
    "powerpc": (["-target", "powerpc-unknown-linux-gnu"],
                r"\tlwz\s+(%r\d+),\d+\(%r1\)\n\tstw\s+\1,\d+\(%r1\)"),
}[arch]
for level in ("-O2", "-O3", "-Os"):
    text = subprocess.check_output([cc, *flags, level, "-S", source, "-o", "-"], text=True)
    for name in ("keep_result", "pass_and_return", "forward_result"):
        body = re.search(rf"^{name}:\n(.*?)^\.size {name}\b", text, re.M | re.S)[1]
        assert not re.search(copies, body), (level, name, body)
        if name == "forward_result":
            code = [re.sub(r"\s+", " ", line.strip()) for line in body.splitlines() if re.match(r"\t[a-z]", line)]
            assert code == ["b make_cells"], ("not a single jump", level, body)
