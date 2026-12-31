# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Vectors have the alignment of C: their size, but at most 16 bytes on AArch64 and 8 on ARM."""
import subprocess
import sys
from pathlib import Path

cc, source, arch = sys.argv[1:]
targets = {
    "x86_64": (64, "x86_64-unknown-linux-gnu", "x86_64-unknown-linux-gnu -march=x86-64-v3", "x86_64-pc-windows-gnu"),
    "aarch64": (16, "aarch64-unknown-linux-gnu"),
    "arm": (8, "armv7-unknown-linux-gnueabihf", "thumbv6m-none-eabi"),
    "mips": (64, "mips-unknown-linux-gnu -march=mips32r2 -mabi=32", "mips64-unknown-linux-gnu -march=mips64r2 -mabi=64"),
    "powerpc": (64, "powerpc-unknown-linux-gnu"),
}


def check(command, limit):
    subprocess.check_call([cc, "-target", *command.split(), "-O1", f"-DLIMIT={limit}", "-S", source, "-o", "-"],
                          stdout=subprocess.DEVNULL)


limit, *commands = targets[arch]
for command in commands:
    check(command, limit)
# A model may state another limit.
if arch == "x86_64":
    Path("capped.xm").write_text('abi "capped" { architecture = "x86-64"; address_bits = 64; '
                                 'inherits = "sysv_abi"; vector_alignment_limit = 16; }\n')
    check(commands[0] + " --model=capped.xm -mabi=capped", 16)
