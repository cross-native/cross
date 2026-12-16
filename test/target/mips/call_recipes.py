# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check the split cost and restore placement before expanding the recipes."""
import re
import subprocess
import sys

cc, source, output = sys.argv[1:]
address = "global.address @words"
constant = "constant 305419896:u32"


def check(body, calls, form, sink=False):
    before, *parts = body.split("call @fold,")
    assert len(parts) == calls, body
    for recipe in address, constant:
        initial = re.search(r"(%\d+:i32)\((\$\w+)\) = mips\." + re.escape(recipe), before)
        assert initial, body
        value, reg = initial.groups()
        store = re.search(r"mips\.store (slot\d+:i32), %\d+:i32\(" + re.escape(reg) + r"\)", before)
        if form:
            assert not store, body
            restore = recipe
        else:
            assert store, body
            restore = "load.signed " + store[1] + " load"
        for part in parts:
            assert f"{value}({reg})" in part.splitlines()[0], body
            result = f"({reg}) = mips.{restore}"
            assert part.count(result) == 1, body
            if form:
                assert (result not in part.split("\nbb")[0]) == sink, body


def run(arch, abi, level, remat, dce):
    flags = ["-frematerialize" if remat else "-fno-rematerialize",
             "-fmachine-dce" if dce else "-fno-machine-dce"]
    dump = subprocess.run([cc, "-target", arch + "-unknown-elf", "-march=vr4300",
                           "-mabi=" + abi, level, *flags, "-fno-omit-frame-pointer",
                           "-fno-eval-calls", "-S", "--print-machine-after=materialize-call-splits",
                           source, "-o", output], text=True, stderr=subprocess.PIPE, check=True).stderr

    def body(name):
        return dump.split("function " + name + "\n")[1].split("# Machine IR")[0]

    # A single save and two reloads beat four issue slots, even at speed.
    check(body("rounds"), 2, False)
    form = remat and level == "-O2"
    check(body("arm"), 1, form, dce)
    if form:
        late = body("late")
        assert late.count("call @fold,") == 2, late
        assert late.count(" = mips." + address) == 3, late
        assert late.count(" = mips." + constant) == (2 if dce else 3), late


for arch in "mips", "mipsel":
    for abi in "o32", "x32":
        run(arch, abi, "-O2", True, True)
        run(arch, abi, "-O2", True, False)
        run(arch, abi, "-Os", True, True)
        run(arch, abi, "-O2", False, True)
