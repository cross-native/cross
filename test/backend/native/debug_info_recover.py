# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check that a parameter can be described after its ABI register is reused."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, arch, directory = sys.argv[1:]
dump = shutil.which("llvm-dwarfdump")
if not dump:
    sys.exit(77)
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
source = Path(__file__).with_suffix(".x")
obj = work / "recover.o"
flags, incoming = {
    "x86_64": (["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"], 5),
    "aarch64": (["-target", "aarch64-none-elf", "-mabi=aapcs64"], 0),
    "mips": (["-mprofile=vr4300-o32"], 4),
}[arch]
subprocess.run([cc, "-c", "-g", "-O2", "-fno-eval-calls", *flags, source, "-o", obj], check=True)
subprocess.run([dump, "--verify", obj], check=True)
info = subprocess.check_output([dump, "--debug-info", obj], text=True)
param = re.search(r'DW_AT_name\s+\("incoming"\)(.*?)(?=\n0x|\Z)', info, re.S)
assert param and f"DW_OP_entry_value(DW_OP_reg{incoming} " in param[1], arch

# An unread parameter can be elided at callers and has no ABI entry value.
ignored = re.search(r'DW_AT_name\s+\("ignored"\)(.*?)(?=\n0x|\Z)', info, re.S)
assert ignored and "DW_OP_entry_value" not in ignored[1], arch
