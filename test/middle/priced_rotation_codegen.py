# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import re
import subprocess
import sys
import tempfile
from pathlib import Path


def branch_counts(flags):
    result = subprocess.run(
        [sys.argv[1], *flags, "-S", "--print-machine-after=selection",
         sys.argv[2], "-o", "-"],
        check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True,
    )
    bodies = dict(re.findall(r"^function (\S+)\n(.*?)(?=^# Machine IR|\Z)",
                             result.stderr, re.MULTILINE | re.DOTALL))
    return {name: bodies[name].count("  conditional-branch")
            for name in ("join_scores", "indexed_scores", "raise_equal")}


def check(flags, extra_guard):
    # The two functions have the same diamond and zero-trip exits. A copied
    # test adds a guard to the first. The second consumes the widened index.
    counts = branch_counts(flags)
    joined, indexed = counts["join_scores"], counts["indexed_scores"]
    if joined != indexed + extra_guard:
        raise AssertionError(f"{flags}: {joined} and {indexed} selected branches")


test_arch = sys.argv[3]
targets = [
    (["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-march=x86-64-v3"], False),
    (["-target", "aarch64-none-elf", "-march=cortex-a57"], False),
]
for arch in ("mips", "mipsel"):
    for likely in ("-mbranch-likely", "-mno-branch-likely"):
        targets.append((["-target", arch + "-unknown-elf", "-march=vr4300", "-mabi=o32", likely], True))
for target, wide_iv in targets:
    if not target[1].startswith(test_arch):
        continue
    for level in ("-O2", "-O3", "-Os", "-Oz"):
        flags = [*target, level]
        speed = level in ("-O2", "-O3")
        check(flags, int(wide_iv and speed))
        if wide_iv and speed:
            # In the triangle the only unconditional incoming edge can fall
            # through. Fixing the original order makes the transfer payable.
            for order, extra in (([], 0), (["-fno-reorder-blocks"], 1)):
                selected = branch_counts([*flags, *order])
                actual = selected["raise_equal"]
                expected = selected["indexed_scores"] + extra
                if actual != expected:
                    raise AssertionError(f"{flags + order}: triangle has {actual} branches, expected {expected}")

if test_arch == "mips":
    # The samples on offsets seven and nine belong to the two unconditional
    # arms of the inner diamond. A layout can give the hotter arm fallthrough.
    with tempfile.TemporaryDirectory() as folder:
        profile = Path(folder) / "trip.prof"
        for first, second, expected in ((10000, 10000, 1), (10000, 100, 0), (100, 100, 0)):
            counts = {7: first, 9: second}
            samples = "".join(f" {offset}: {counts.get(offset, 100)}\n" for offset in range(16))
            profile.write_text(f"join_scores:{first + second + 1400}:100\n" + samples)
            check(["-mprofile=vr4300-o32", "-O2", "-fprofile-sample-use=" + str(profile)], expected)
