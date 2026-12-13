# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise call weights, shared variants and independent growth budgets."""

from pathlib import Path
import re
import subprocess
import sys

cc, work = sys.argv[1:]
root = Path(work)
root.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".x")


def assembly(src, *flags):
    return subprocess.check_output(
        [cc, "-target", "x86_64-unknown-linux-gnu", "-S", "-fno-eval-calls",
         *flags, src, "-o", "-"], text=True)


def check(expected, *flags):
    text = assembly(source, *flags)
    found = re.findall(r"^scrub[.]const[.]1_(\w+):", text, re.M)
    assert sorted(found) == sorted(expected), (flags, found, text)
    if "6" in expected:
        assert len(re.findall(r"\b(?:call|jmp)\s+scrub[.]const[.]1_6\b", text)) == 4, text


check("56", "-O3")
check("", "-O2")
check("56", "-O2", "-fipa-cp-clone")
check("", "-O3", "-fno-ipa-cp-clone")
check("", "-O3", "-fipa-cp-unit-growth=0")
check("", "-O3", "-fipa-cp-function-growth=0")
check("5", "-O3", "-fipa-cp-function-growth=30")
check("5", "-O3", "-fipa-cp-unit-growth=1", "-flarge-unit-insns=800")
check("", "-O3", "-fipa-cp-unit-growth=1", "-flarge-unit-insns=0")

# A sampled call that never ran overrides the static loop estimate.
profile = root / "cold.prof"
profile.write_text("walk:600:100\n 0: 100\n 1: 100\n 2: 100\n 3: 100\n"
                   " 4: 100\n 5: 100\n 6: 0 scrub:0\n")
check("6", "-O3", "-fprofile-sample-use=" + str(profile))

# Two different origins compete for one allowance. The later, more
# frequent call wins even when the first could pay for a copy too.
pair = root / "pair.x"
pair.write_text("""
[[noinline, link_name("left")]]
static u32 left(in u32 x, in u32 k) { return (x ^ (k * 17u32 + 1u32)) + x; }
[[noinline, link_name("right")]]
static u32 right(in u32 x, in u32 k) { return (x ^ (k * 19u32 + 1u32)) + x; }
global u32 both(in u32 x, in u32 n, in u32 k) {
    x = left(x, k) + right(x, k);
    x = left(x, 2u32);
    x = left(x, 2u32);
    do { x = right(x, 2u32); } while (--n != 0u32);
    return x;
}
""")
for floor, expected in [(300, ["right"]), (600, ["left", "right"])]:
    text = assembly(pair, "-O3", "-fipa-cp-unit-growth=1", f"-flarge-unit-insns={floor}")
    assert sorted(re.findall(r"^(left|right)\.const\.1_2:", text, re.M)) == expected, text

# An explicit byte allowance supersedes the percentage.
loops = source.with_name("inline_loops.x")
for flags, kept in [
    ([], False),
    (["-finline-unit-growth=0"], True),
    (["-finline-unit-growth=0", "-finline-group-allowance=4096"], False),
    (["-finline-group-growth=0"], True),
]:
    text = assembly(loops, "-O3", *flags)
    body = re.search(r"^scramble_loop:\n(.*?)^\s*\.size\s+scramble_loop,", text, re.M | re.S)
    assert body and bool(re.search(r"\bcall\s+scramble\b", body[1])) == kept, (flags, text)
