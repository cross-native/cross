# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import re
import subprocess
import sys


def check(flags, copied):
    ir = subprocess.check_output(
        [sys.argv[1], *flags, "-emit-llvm", sys.argv[2], "-o", "-"], text=True)
    functions = dict(re.findall(r'^define .*?@"(\w+)"\([^\n]*\{\n(.*?)^\}',
                                ir, re.M | re.S))
    blocks = lambda name: re.split(r'^\w[\w.]*:\n', functions[name], flags=re.M)[1:]
    # A miss after the first comparison uses its already loaded byte.
    # Count the tests that actually read bytes, independent of block order.
    tested = sum("load i8," in block and "br i1" in block and "icmp eq" in block
                 for block in blocks("scan_windows"))
    if tested != 1 + copied:
        raise AssertionError(f"{flags} scan_windows has {tested} loaded comparison blocks")
    if "load i8," in blocks("trailing")[0] or "load i8," in blocks("step")[0]:
        raise AssertionError(f"{flags} a byte load precedes its guard")
    # The entry byte reaches the use before the store. The store may
    # alias it, so the subsequent use needs its own ordinary read.
    store_block = next(b for b in blocks("overwrite") if "store i8" in b)
    before, after = store_block.split("store i8", 1)
    reads = before.count("load i8,"), after.count("load i8,")
    if reads != (int(not copied), 1):
        raise AssertionError(f"{flags} overwrite has {reads} reads around its store")
    if not any("load i8," in b and "ret i32" in b for b in blocks("changed")):
        raise AssertionError(f"{flags} changed reused a byte across a loop write")
    if functions["observed"].count("load volatile i8,") != 2:
        raise AssertionError(f"{flags} observed changed the volatile reads")


targets = [
    ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-march=x86-64-v3"],
    ["-target", "aarch64-none-elf", "-march=cortex-a57"],
]
for arch in ("mips", "mipsel"):
    for likely in ("-mbranch-likely", "-mno-branch-likely"):
        targets.append(["-target", arch + "-unknown-elf", "-march=vr4300", "-mabi=o32", likely])
for target in targets:
    for level in ("-O2", "-O3"):
        check([*target, level], True)
        check([*target, level, "-fno-tree-loop-rotate"], False)
    for level in ("-Os", "-Oz"):
        check([*target, level], False)
