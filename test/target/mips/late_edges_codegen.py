# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check the signed merge offsets and hazard distances that QEMU interlocks."""
from pathlib import Path
import re
import subprocess
import sys

cc = sys.argv[1]
directory = Path(__file__).resolve().parent


def instructions(source, function, *flags):
    asm = subprocess.check_output([cc, "-S", "-O2", *flags, directory / source,
                                   "-o", "-"], text=True)
    body = asm.split("\n" + function + ":\n")[1].split(".end " + function)[0]
    return [line.strip() for line in body.splitlines() if re.match(r"^\t[a-z]", line)]


for arch, offsets in [("mips", (0, 7)), ("mipsel", (7, 0))]:
    for stride in (32760, 32761):
        words = instructions("merge_step_limit.x", "copy_sparse", "-target", arch + "-unknown-elf",
                             "-march=vr4300", "-mabi=o32", f"-DSTRIDE={stride}")
        load, store = (next(i for i, word in enumerate(words) if word.startswith(op + "\t"))
                       for op in ("ldr", "sdl"))
        adjustment, base = 0, r"\$\w+"
        if stride == 32760:
            # The stores through the stepped pointer leave their load a gap.
            steps = [re.fullmatch(r"addiu\t(\$\w+),\1,-32760", word) for word in words[:store]]
            base = "|".join(re.escape(step[1]) for step in steps if step)
            assert base and store > load + 1, words
            adjustment = stride
        for index, (op, offset) in enumerate(zip(("sdl", "sdr"), offsets)):
            word = words[store + index]
            assert re.fullmatch(rf"{op}\t\$\w+,{offset + adjustment}\((?:{base})\)", word), words

unscheduled = ["-fno-schedule-insns2", "-fno-delayed-branch"]
for cpu in ("r3000", "vr4300", "mips32r2"):
    flags = ["-target", "mips-unknown-elf", "-march=" + cpu, "-mabi=o32", *unscheduled]
    status = instructions("late_hazard_edges.x", "status_roundtrip", *flags)
    at = next(i for i, word in enumerate(status) if word.startswith("mtc0\t"))
    read = next(i for i in range(at + 1, len(status)) if status[i].startswith("mfc0\t"))
    assert status[at + 1:read] == (["ehb"] if cpu == "mips32r2" else ["nop"] * 4), status
    compare = instructions("late_hazard_edges.x", "compare_products", *flags, "-fno-if-conversion")
    comparisons = [i for i, word in enumerate(compare) if word.startswith("c.lt.s\t")]
    assert len(comparisons) == 2, compare
    for at in comparisons:
        offset = 1
        if cpu == "r3000":
            assert compare[at + 1] == "nop", compare
            offset += 1
        assert compare[at + offset].startswith("bc1"), compare

for option in ("-mfix4300", "-mno-fix4300"):
    body = instructions("late_hazard_edges.x", "compare_products", "-mprofile=n64", option,
                        *unscheduled)
    first, second = [i for i, word in enumerate(body) if word.startswith("mul.s\t")]
    assert (second == first + 1) == (option == "-mno-fix4300"), body
