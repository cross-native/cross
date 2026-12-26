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


def main(cc, arch):
    qemu = shutil.which("qemu-x86_64")
    if not qemu:
        return 77
    plugin = Path(os.getenv("CROSS_QEMU_INSN_PLUGIN", Path(qemu).with_name("insn.so")))
    if not plugin.is_file():
        return 77

    target, generate, first = {
        "mips": (["mips-unknown-elf", "-march=vr4300", "-mabi=x32"], statements, 1024),
        "aarch64": (["aarch64-unknown-linux-gnu"], copies, 1024),
        "x86_64": (["x86_64-unknown-linux-gnu"], locals_taken, 1024),
    }[arch]
    counts = []
    for n in (first, first * 2):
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
    # Doubling the size costs about 1.85 times the work on statements,
    # 1.80 on copies and 2.35 on address-taken locals with GCC and Clang.
    limit = {"mips": 1.88, "aarch64": 1.83, "x86_64": 2.38}[arch]
    if counts[1] > limit * counts[0]:
        sys.exit(f"doubling the input exceeded {limit:g} times the compiler instructions")
    return 0


sys.exit(main(*sys.argv[1:]))
