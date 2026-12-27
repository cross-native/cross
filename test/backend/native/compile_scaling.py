# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Count the host instructions of cc with QEMU's insn plugin."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


def statements(n):
    body = "".join(f"x = (x ^ {i}u32) * 33u32;\n" for i in range(n))
    return "global u32 chain(u32 x) {\n" + body + "return x;\n}\n"


def copies(n):
    body = "".join(f"d[{i}] = s[{i}];\n" for i in range(n))
    return ("struct Pair {u32 x, y;};\n"
            "global void copy(struct Pair *d, const struct Pair *s) {\n" + body + "}\n")


def locals_taken(n):
    body = "".join(f"u32 t{i} = x; touch(&t{i}); x ^= t{i};\n" for i in range(n))
    return "global void touch(u32 *);\nglobal u32 calls(u32 x) {\n" + body + "return x;\n}\n"


def checksum(n):
    body = "".join(f"x = x * 31u32 + p[{i}];\n" for i in range(n))
    return "global u32 checksum(u32 x, const u32 *p) {\n" + body + "return x;\n}\n"


def main(cc, arch):
    qemu = shutil.which("qemu-x86_64")
    if not qemu:
        return 77
    plugin = Path(os.getenv("CROSS_QEMU_INSN_PLUGIN", Path(qemu).with_name("insn.so")))
    if not plugin.is_file():
        return 77

    target, generate, limit = {
        "mips": (["mips-unknown-elf", "-march=vr4300", "-mabi=x32"], statements, 2.15),
        "aarch64": (["aarch64-unknown-linux-gnu"], copies, 2.3),
        "x86_64": (["x86_64-unknown-linux-gnu"], locals_taken, 2.8),
    }[arch]
    check(qemu, plugin, cc, target, generate, 512, limit)
    if arch == "mips":
        # The loads are ready together, unlike the operations of a chain.
        check(qemu, plugin, cc, target, checksum, 96, 2.7)
    return 0


def check(qemu, plugin, cc, target, generate, size, limit):
    counts = []
    for n in (size, 2 * size, 4 * size):
        source = Path(f"{generate.__name__}-{n}.x")
        source.write_text(generate(n))
        run = subprocess.run([qemu, "-plugin", str(plugin) + ",inline=true", "-d", "plugin",
                              cc, "-target", *target, "-O2", "-S", source, "-o", os.devnull],
                             stderr=subprocess.PIPE, text=True)
        match = re.search(r"total insns: (\d+)", run.stderr)
        if run.returncode or not match:
            sys.exit(run.stderr)
        counts.append(int(match[1]))
        print(source, counts[-1], flush=True)
    # Compare increments, so that the fixed cost of a compilation does not
    # count. Twice as many added statements cost twice as much when linear.
    growth = (counts[2] - counts[1]) / (counts[1] - counts[0])
    print(f"growth {growth:.3f}, limit {limit:g}")
    if growth > limit:
        sys.exit("the cost of a statement grows with the size of the input")


sys.exit(main(*sys.argv[1:]))
