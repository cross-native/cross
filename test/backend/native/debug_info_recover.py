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

if arch == "aarch64":
    # At -O0 the allocator recycles these two homes for arithmetic results.
    source = source.with_name("debug_info_spill.x")
    subprocess.run([cc, "-c", "-g", "-O0", *flags, source, "-o", obj], check=True)
    subprocess.run([dump, "--verify", obj], check=True)
    info = subprocess.check_output([dump, "--debug-info", obj], text=True)
    for name in ("first", "second"):
        parameter = re.search(r'DW_AT_name\s+\("' + name + r'"\)(.*?)(?=\n0x|\Z)', info, re.S)
        assert parameter and re.search(r"DW_OP_fbreg -\d+.*?DW_OP_entry_value", parameter[1], re.S)

    # One incoming value already occupies the phi's home. The join still
    # defines the result on that edge, without a machine store.
    subprocess.run([cc, "-c", "-g", "-O2", "-fno-register-allocation", *flags, source, "-o", obj], check=True)
    subprocess.run([dump, "--verify", obj], check=True)
    info = subprocess.check_output([dump, "--debug-info", obj], text=True)
    lines = subprocess.check_output([dump, "--debug-line", obj], text=True)
    line = next(i for i, s in enumerate(source.read_text().splitlines(), 1) if "seen = picked;" in s)
    pc = int(re.search(r"^(0x[\da-f]+)\s+" + str(line) + r"\s+", lines, re.M)[1], 16)
    picked = info.split('("picked")', 1)[1].split("\n0x", 1)[0]
    assert any(int(a, 16) <= pc < int(b, 16) for a, b in
               re.findall(r"\[(0x[\da-f]+), (0x[\da-f]+)\): DW_OP_fbreg", picked))
