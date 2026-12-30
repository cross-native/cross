# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Resolve static indirect functions with a minimal startup loop."""
from itertools import product
from pathlib import Path
import shutil
import subprocess
import sys

clang, ld, arch = sys.argv[1:]
readelf = shutil.which("readelf") or shutil.which("llvm-readelf")
if not readelf or not shutil.which(clang):
    sys.exit(77)
target, cpu, reloc, size = {
    "arm": ("armv7-linux-gnueabihf", "arm", "R_ARM_IRELATIVE", 8),
    "aarch64": ("aarch64-linux-gnu", "aarch64", "R_AARCH64_IRELATIVE", 24),
    "powerpc": ("powerpc-linux-gnu", "ppc", "R_PPC_IRELATIVE", 12),
}[arch]
runner = shutil.which("qemu-" + cpu)
states = (["-marm"], ["-mthumb"]) if arch == "arm" else ([],)
for mode, flags in product(states, (["-fno-pic"], ["-fPIC", "-ftls-model=initial-exec"])):
    for obj, defines in (("input.o", []), ("functions.o", ["-DSERVICES"])):
        subprocess.run([clang, "--target=" + target, *mode, *defines, *flags, "-ffreestanding",
                        "-ffunction-sections", "-O1", "-c", Path(__file__).with_suffix(".c"),
                        "-o", obj], check=True)
    for opts, count in (([], 2), (["--gc-sections"], 1)):
        subprocess.run([ld, *opts, "input.o", "functions.o", "-o", "image"], check=True)
        records = subprocess.check_output([readelf, "-Wr", "image"], text=True)
        assert records.count(reloc) == count, records
        names = subprocess.check_output([readelf, "-Ws", "image"], text=True)
        assert "IFUNC" in names, "missing GNU indirect function type"
        bounds = {row.split()[-1]: int(row.split()[1], 16)
                  for row in names.splitlines() if "_iplt_" in row}
        prefix = "__rel_iplt_" if arch == "arm" else "__rela_iplt_"
        assert bounds[prefix + "end"] - bounds[prefix + "start"] == count * size
        if runner:
            subprocess.run([runner, "./image"], check=True, timeout=10)
