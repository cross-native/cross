# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A copied fast path still has one fallback call at the original site."""
from pathlib import Path
import re
import subprocess
import sys

cc, output = sys.argv[1:]
source = Path(__file__).with_suffix(".x")


def check(enabled, *flags):
    cmd = [cc, "-target", "aarch64-none-elf", *flags, "-fno-eval-calls",
           "--print-inlining", "-S", source, "-o", output]
    result = subprocess.run(cmd, text=True, stderr=subprocess.PIPE, check=True)
    decisions = [row.split("\t") for row in result.stderr.splitlines()
                 if row.startswith("inline-call\t")]
    selected = [(r[1], r[2]) for r in decisions if r[6] == "taken"
                and r[1] in ("exercise", "exclusions", "elsewhere")]
    assert selected == ([("exercise", "guard")] if enabled else []), (flags, selected)
    asm = Path(output).read_text()
    body = re.search(r"^exercise:\n(.*?)^\s*\.size\s+exercise,", asm, re.M | re.S)
    assert body and len(re.findall(r"^\s*bl\s+guard$", body[1], re.M)) == 1, flags
    for name in ("guard", "blocked", "writing", "observing", "addressed", "recursive"):
        assert f"\n{name}:\n" in asm, (flags, name)


profile = Path(output).with_suffix(".prof")
profile.write_text("elsewhere:300:100\n 0: 100\n")
for level in ("-O2", "-O3"):
    check(True, level)
    check(True, level, "-g")
    check(True, level, "-DSHORT_PATH=[[likely]]")
    check(False, level, "-DSHORT_PATH=[[unlikely]]")
    check(False, level, "-DSHORT_PATH=[[likely]]", "-fprofile-sample-use=" + str(profile))
    check(False, level, "-fno-partial-inlining")
    check(False, level, "-finline-group-growth=0")
    check(False, level, "-finline-limit=1")
    check(False, level, "-fpartial-inlining", "-fno-inline")
    check(False, level, "-fno-inline-functions")
check(True, "-O2", "-fpartial-inlining", "-finline-group-growth=512")
check(False, "-Os")
check(False, "-Oz")
