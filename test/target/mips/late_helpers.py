# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

from pathlib import Path
import re
import subprocess
import sys

cc, sources, output = sys.argv[1:]
out = Path(output)
out.mkdir(parents=True, exist_ok=True)

for target in ("mips", "mipsel"):
    for cpu in ("r3000", "vr4300", "mips32r2", "mips32r6"):
        def dump(source, *flags):
            return subprocess.run(
                [cc, "-S", "-O2", "-fno-eval-calls", "-fcheck-machine-writes", "-mabi=o32", "-march=" + cpu,
                 "-target=" + target + "-unknown-elf", *flags, "--print-machine-after=final",
                 Path(sources) / source, "-o", out / f"{source}-{cpu}-{target}.s"],
                check=True, capture_output=True, text=True).stderr

        patch = dump("patch_layout.x")
        for width, op in ((1, "lbu"), (2, "lhu"), (4, "lw")):
            assert re.search(rf"\.end-{width} reloc\(lo\).*\n\s+\$t1:i\d+ = mips\.insn\.{op} ", patch)
        dynamic = dump("vla.x", "-funwind-tables")
        assert re.search(r"mips\.insn\.s[wd] \$ra:i\d+, \$sp:i\d+, .*store", dynamic)
        assert "mips.insn.li " in dynamic

        # nested has two variable arrays. The calls to bound and ten
        # each need a probe at the bottom of a small outgoing area,
        # with no additional page loop.
        assembly = (out / f"vla.x-{cpu}-{target}.s").read_text()
        nested = re.search(r"_nested:\n(.*?)(?:\.size|\.end)", assembly, re.S)
        assert nested, (target, cpu)
        body = nested[1]
        assert len(re.findall(r"\bsltiu[^\n]*4096", body)) == 2, (target, cpu)
        assert len(re.findall(r"\bsw\s+\$zero,\s*(?:0)?\(\$sp\)", body)) == 6, (target, cpu)
