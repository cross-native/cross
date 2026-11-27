# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

from pathlib import Path
import subprocess
import sys

cc, source, runtime_source, output = sys.argv[1:]
output = Path(output)
output.mkdir(parents=True, exist_ok=True)

def dump(name, source, target, *options):
    return subprocess.run(
        [cc, "-S", "-O2", "-fno-eval-calls", "--print-machine-after=final",
         *target, *options, source, "-o", output / f"{name}.s"],
        check=True, text=True, capture_output=True).stderr

o32 = ("-target=mips-unknown-elf", "-march=r3000", "-mabi=o32")
n64 = ("-target=mips64-unknown-elf", "-march=mips64r2", "-mabi=n64")
cases = (
    ("near", source, o32, (), ("mips.control.jal @far_callee reloc(jump26)",
                               "mips.control.j @far_callee reloc(jump26)", "tail-transfer")),
    ("far", source, o32, ("-mlong-calls",), ("reloc(hi)", "reloc(lo)", "mips.control.jalr", "mips.control.jr")),
    ("large", source, n64, ("-mcmodel=large",), ("reloc(highest)", "reloc(higher)", "reloc(hi)", "reloc(lo)")),
    ("pic", source, n64, ("-fPIC",), ("reloc(call16)", "reloc(got_page)", "reloc(got_ofst)", "%gp_rel")),
    ("indirect", runtime_source, o32, (), ("mips.control.jalr",)),
)
for name, unit, target, options, expected in cases:
    ir = dump(name, unit, target, *options)
    for instruction in expected:
        assert instruction in ir, f"{name}: missing {instruction}"
