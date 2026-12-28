# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def check(flags, enabled):
    ir = subprocess.check_output([sys.argv[1], *flags, "-emit-llvm", sys.argv[2], "-o", "-"],
                                 text=True)
    for name in ("last", "first", "distinct", "byte_end", "watch", "external", "short_object"):
        body = ir.split('@"' + name + '"(', 1)[1].split("\n}", 1)[0]
        loads = re.findall(r"load i64, .*?, align (\d+)", body)
        width = {"last": "4", "first": "2", "distinct": "4", "byte_end": "1"}.get(name)
        expected = [width, width] if enabled and width else []
        assert loads == expected, (flags, name, body)


test_arch = sys.argv[3]
for level in ("-O2", "-O3"):
    for target in ("aarch64-none-elf", "x86_64-unknown-linux-gnu"):
        if not target.startswith(test_arch):
            continue
        common = ["-target", target, level]
        check(common, True)
        check([*common, "-fno-tree-loop-distribute-patterns"], False)
        if target.startswith("aarch64"):
            check([*common, "-mstrict-align"], False)
    if test_arch == "mips":
        check(["-mprofile=vr4300-o32", level], False)


# Word searches use the selected ABI's integer carriers. The same
# processor can have both 32-bit and 64-bit calling conventions.
def searches(flags, load, defaults, short=()):
    names = ("until_zero", "zero_prefix", "find_half", "find_char", "string_order")
    with tempfile.TemporaryDirectory() as folder:
        profile = Path(folder) / "visits.prof"
        for trips, expected in ((None, defaults), (0, ()), (4, short), (256, names)):
            opts = []
            if trips == 0:
                opts.append("-fno-tree-early-exit-vectorize")
            elif trips:
                # Keep 100 preheader entries. string_order starts its
                # loop one line earlier than the counted searches.
                visits = 100 * trips
                with profile.open("w") as out:
                    for name in names:
                        first = visits if name == "string_order" else 100
                        out.write(f"{name}:100000:100\n 0: 100\n 1: 100\n 1.1: {first}\n 1.2: {first}\n"
                                  f" 2: {first}\n 2.1: {visits}\n 2.2: {visits}\n"
                                  f" 3: {visits}\n 3.1: {visits}\n 3.2: {visits}\n 4: 100\n")
                opts.extend((f"-fprofile-sample-use={profile}", "-fno-reorder-blocks-and-partition"))
            asm = subprocess.check_output([sys.argv[1], *flags, "-O3", *opts, "-S", sys.argv[2], "-o", "-"],
                                          text=True)
            for name in (*names, "observe"):
                body = asm.split(f"\n{name}:")[1].split(".size")[0]
                wide = bool(re.search(r"(?m)^\s*" + load, body))
                assert wide == (name in expected), (flags, name, trips)


if test_arch == "mips":
    for profile in ("r3000-o32", "vr4300-o32", "vr4300-x64"):
        wide = profile.endswith("x64")
        # An early sentinel can benefit from the peeled prefix alone.
        searches(["-mprofile=" + profile], r"ld\s" if wide else r"lw\s",
                 ("until_zero",) if wide else ("until_zero", "zero_prefix"), ("until_zero",))
if test_arch == "powerpc":
    searches(["-mprofile=powerpc-linux"], r"lwzx?\s", ("zero_prefix",))
if test_arch == "arm":
    for mode in ("-marm", "-mthumb"):
        defaults = ("zero_prefix",) if mode == "-mthumb" else ("zero_prefix", "find_half", "find_char")
        searches(["-mprofile=arm-eabi", mode], r"ldr\s+\w+,\s*\[r", defaults)
