# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the manual entries. Use host arithmetic for the result oracle."""

import subprocess
import sys
from pathlib import Path

cc, assembler, ld, directory, emulator = sys.argv[1:]
src = Path(__file__).resolve().parent
out = Path(directory)
out.mkdir(exist_ok=True, parents=True)


def call(*args, fail=False):
    p = subprocess.run(args, cwd=out, capture_output=True, text=True, timeout=30)
    assert bool(p.returncode) == fail, (args, p.stderr)
    return p


def assemble(name, source, triple="arm-none-eabi"):
    (out / (name + ".s")).write_text(source)
    call(assembler, "-target", triple, name + ".s", "-o", name + ".o")


def start(heading):
    manual = (src.parents[3] / "doc/targets.md").read_text()
    return manual.split("### " + heading + "\n")[1].split("```text\n")[1].split("```")[0]


def build(profile, fast, extra, zero, prefix="", main_mode=()):
    flags = [cc, "-mprofile=" + profile, "-O2", "-c", "-fcheck-machine-writes"]
    call(*flags, *main_mode, f'-DEXTRA="{extra}"', f'-DZERO="{zero}"',
         src / "main.x", "-o", prefix + "main.o")
    call(*flags, "-marm", f'-DFAST="{fast}"', src / "fast.x", "-o", prefix + "fast.o")


def expected():
    mask = 0xffffffff
    seed = 0x12345678

    def adjust(x):
        return ((x & mask) ^ seed) + 19

    def blend(value, scale):
        product = value * 19
        return (adjust(product >> 32) + adjust(product) + int(scale * 19)) & mask

    a = 0x123456789abcdef0 + seed
    scratch = blend(a, 1.25)
    return scratch ^ blend(a + scratch, 1.75)
