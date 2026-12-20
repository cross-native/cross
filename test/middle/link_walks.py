# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check carried loads, shared index widths and software load delays."""

from pathlib import Path
import re
import subprocess
import sys


def compile_case(point, *flags):
    run = subprocess.run([sys.argv[1], "-S", "-fno-eval-calls", *flags,
                          "--print-machine-after=" + point, Path(__file__).with_suffix(".x"),
                          "-o", "-"], check=True, text=True, capture_output=True)

    def machine(name):
        return run.stderr.split("function " + name + "\n", 1)[1].split("# Machine IR", 1)[0]

    return machine, run.stdout


def check_loads(*flags):
    def entry_loads(body):
        return body.split('\nbb1 ', 1)[0].count(" load")

    on, _ = compile_case("selection", *flags)
    off, _ = compile_case("selection", *flags, "-fno-tree-pre")
    for name in ("sum_links", "sum_indices", "sum_list"):
        assert entry_loads(on(name)) == 1 and entry_loads(off(name)) == 0, (flags, name)
        assert on(name).count(" load") == (3 if name == "sum_list" else 2), (flags, name)
    assert on("observe").count(" load side-effects") == 2, flags
    assert entry_loads(on("update")) == 0 and on("update").count(" load") == 2, flags


def check_mips(*flags):
    for option in ([], ["-fno-cprop-registers"]):
        machine, _ = compile_case("schedule-instructions", *flags, *option)
        body = machine("search")
        index = re.search(r"(%\d+:i32) = mips.reinterpret %\d+:i16\n  conditional-branch \1,", body)
        assert index and ("mips.shl " + index[1] + "," in body) == (not option), (flags, option)


def check_delay(*flags):
    for option in ([], ["-fno-schedule-insns2"]):
        _, asm = compile_case("final", *flags, *option)
        body = asm.split("\nprefix:\n", 1)[1].split(".end prefix")[0]
        gap = "nop" if option else r"addiu\s+[^\n]+,1"
        assert re.search(r"\blw\s+[^\n]+\n\s+" + gap + r"\n\s+addu\s", body), flags

        # Leave the stack address in the loop to cover the incoming load.
        _, asm = compile_case("final", *flags, "-fno-tree-fre", "-fno-move-loop-invariants", *option)
        body = asm.split("\nsearch:\n", 1)[1].split(".end search")[0]
        words = [line.strip() for line in body.splitlines() if line.startswith("\t")]
        at = next(i for i, word in enumerate(words) if word.startswith("lhu") and ",4(" in word)
        ops = [word.split()[0] for word in words[at + 1:at + 4]]
        assert ops == (["nop", "beq", "addiu"] if option else ["addiu", "beq", "sll"]), (flags, ops)
        # There is no independent word between the key load and its branch.
        assert re.search(r"\blw\s+[^\n]+\n\s+nop\n\s+beq\s", body), flags


test_arch = sys.argv[2]
for level in ("-O2", "-O3"):
    if test_arch == "x86_64":
        for abi in ("x", "sysv_abi", "ms_abi"):
            check_loads("-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi, level)
    if test_arch == "aarch64":
        check_loads("-target", "aarch64-none-elf", level)
    if test_arch == "mips":
        for arch in ("mips", "mipsel"):
            for cpu in ("r3000", "vr4300", "mips32r2"):
                flags = ("-target", arch + "-unknown-elf", "-march=" + cpu, "-mabi=o32", level)
                check_loads(*flags)
                check_mips(*flags)
                if cpu == "r3000":
                    check_delay(*flags)
