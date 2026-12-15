# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check load placement, the two uses of a comparison and the optimization switches."""

from pathlib import Path
import re
import subprocess
import sys


def compile_case(*flags):
    result = subprocess.run([sys.argv[1], "-S", "-fno-eval-calls", *flags,
                             "--print-machine-after=selection", Path(__file__).with_suffix(".x"),
                             "-o", "-"], capture_output=True, text=True, check=True)

    def asm(name):
        return result.stdout.split(f"\n{name}:\n", 1)[1].split(f".size {name},", 1)[0]

    def machine(name):
        return result.stderr.split(f"function {name}\n", 1)[1].split("# Machine IR", 1)[0]

    return asm, machine


def check(target, *flags):
    asm, machine = compile_case(*flags)
    follow = asm("follow")
    choose = machine("choose")
    blocks = re.split(r"^bb\d+ ", choose, flags=re.M)
    loads = [block.count(" load") for block in blocks if " load" in block]
    assert sorted(loads) == [1, 2], (flags, loads)
    assert any(block.count(".phi ") == 2 and " load" not in block for block in blocks), flags
    assert machine("changed").count(" load") == 3, flags
    assert machine("observed").count(" load side-effects") == 3, flags

    _, disabled = compile_case(*flags, "-fno-tree-pre")
    assert any(".phi " in block and " load" in block for block in
               re.split(r"^bb\d+ ", disabled("choose"), flags=re.M)), flags

    if target == "x86":
        assert re.search(r"sbbq\s+(%\w+), \1\n\s+movzwl\s+6\(%\w+,\1,2\)", follow), flags
        assert follow.count("cmpl") == 1 and follow.count("movzwl\t6(") == 1, flags
        assert "sbbq" in asm("visits") and "cmov" not in asm("visits"), flags
        assert asm("slot").count("cmpl") == 1 and "cmov" in asm("slot"), flags
        assert asm("choose").count("cmov") == 2, flags
        off, _ = compile_case(*flags, "-fno-compare-select-fusion")
        assert "sbbq" not in off("follow") and "sbbq" not in off("visits"), flags
    elif target == "mips":
        assert re.search(r"\bbeq\s+[^\n]+\n\s+sltu\s+", follow), flags
        assert re.search(r"\bbnel\s+[^\n]+\n\s+sll\s+", follow), flags
    else:
        assert follow.count("cmp ") == 1, flags
        # The selected, zero-extended index is ready for the scaled add.
        assert re.search(r"ldrh w(\d+), [^\n]+[\s\S]*add x\d+, x\d+, x\1, lsl #3", follow), flags
        assert re.search(r"ldrh w(\d+), [^\n]+\n\s+cbz w\1,", asm("slot")), flags
        assert asm("choose").count("csel ") == 2, flags


for level in ("-O2", "-O3"):
    for abi in ("x", "sysv_abi", "ms_abi"):
        check("x86", "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi, level)
    for arch in ("mips", "mipsel"):
        check("mips", "-target", arch + "-unknown-elf", "-march=vr4300", "-mabi=o32", level)
    check("aarch64", "-target", "aarch64-none-elf", level)
