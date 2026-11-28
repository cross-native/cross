# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

from pathlib import Path
import re
import subprocess
import sys

cc, sources, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)


def compare(source, cpu, arch):
    assembly = out / f"{source}-{cpu}-{arch}.s"
    run = subprocess.run(
        [cc, "-S", "-g", "-O2", "-fno-schedule-insns2", "-fno-delayed-branch", "-fno-eval-calls",
         "-mabi=o32", "-march=" + cpu, "-target=" + arch + "-unknown-elf",
         "--print-machine-after=final", Path(sources) / source, "-o", assembly],
        capture_output=True, text=True, check=True)
    reported = {}
    for line in run.stderr.splitlines():
        if line.startswith("  issued "):
            words = reported.setdefault(line.split()[1], [])
        elif line.startswith("    mips.issued."):
            word = re.match(r"    mips\.issued\.(\S+) \((.*?)\)(?= |$)", line)
            assert word, line
            words.append(word.groups())
    emitted = {}
    words = None
    for line in assembly.read_text().splitlines():
        if line.startswith(".ent "):
            words = emitted.setdefault(line.split()[1], [])
        elif line.startswith(".end "):
            words = None
        elif words is not None:
            raw = re.match(r"\s*\.word\s+0x[0-9a-f]+\s+# (\S+)(?: (.*))?$", line)
            insn = raw or re.match(r"\t([a-z][a-z.0-9]*)(?:\t(.*))?$", line)
            if insn:
                words.append((insn[1], insn[2] or ""))
    assert reported.keys() == emitted.keys(), (source, reported.keys(), emitted.keys())
    for name, words in emitted.items():
        assert reported[name] == words, (name, len(reported[name]), len(words))
    return run.stderr


for arch in ("mips", "mipsel"):
    for cpu in ("r3000", "vr4300", "mips32r2", "mips32r6"):
        dump = compare("hazard_padding.x", cpu, arch)
        if cpu == "r3000":
            assert "mips.issued.nop () padding(floating control)" in dump
        elif cpu == "vr4300":
            assert "mips.issued.nop () padding(model class write)" in dump
        else:
            assert "mips.issued.ehb () padding(model execution hazard)" in dump
        if cpu == "r3000":
            schedule = compare("hazard_schedule.x", cpu, arch)
            transfers = re.findall(r"mips\.issued\.mtc1 \(\$\w+,\$f(\d+)\) reads\(([^)]+)\)", schedule)
            odd = [(int(dst), uses.split(",")) for dst, uses in transfers if int(dst) % 2]
            assert odd and all(f"f{dst - 1}" not in uses for dst, uses in odd)
        else:
            after_call = dump.split("  issued cache_after_call\n", 1)[1].split("# Machine IR", 1)[0]
            assert not re.search(r"padding\(model class write\)\n    mips\.issued\.jr", after_call)
        data = compare("issued_windows.x", cpu, arch)
        assert re.search(r"mips\.issued\.lw .* load reads\([^)]+\) writes\([^)]+\)", data)
