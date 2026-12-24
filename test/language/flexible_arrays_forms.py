# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""How the C ABIs pass a structure with a flexible array member, and how debug information describes it."""
import pathlib
import re
import shutil
import subprocess
import sys

cc, arch = sys.argv[1:]
TARGET, ABI = {
    "x86_64": ("x86_64-unknown-linux-gnu", "sysv_abi"),
    "aarch64": ("aarch64-unknown-linux-gnu", "aapcs64"),
    "mips": ("mips64-unknown-linux-gnuabi64", "n64"),
}[arch]
work = pathlib.Path(arch)
work.mkdir(exist_ok=True)
source = work / "forms.x"
source.write_text(f"""
struct closed {{ f64 x; }};
struct open {{ f64 x; f64 rest[]; }};
[[abi("{ABI}")]] global f64 take_closed(in struct closed v) {{ return v.x; }}
[[abi("{ABI}")]] global f64 take_open(in struct open v) {{ return v.x; }}
[[abi("{ABI}")]] global struct closed give_closed(in f64 x) {{ return (struct closed){{ x }}; }}
[[abi("{ABI}")]] global struct open give_open(in f64 x) {{ return (struct open){{ x }}; }}
""")
text = subprocess.check_output([cc, "-O2", "-S", "-target", TARGET, source, "-o", "-"], text=True)
bodies = dict(re.findall(r"^(\w+):\n(.*?)^\.size", text, re.M | re.S))

# As in GCC, the array makes the structure no homogeneous aggregate in
# AAPCS64 and no floating result in n64; System V classifies its fields.
integer = {
    "x86_64": {},
    "aarch64": {"take_open": r"\bx0\b", "give_open": r"\bx0\b"},
    "mips": {"give_open": r"\$(v0|2)\b"},
}[arch]
register = {"x86_64": r"%r[ad][xi]", "aarch64": r"\bx0\b", "mips": r"\$(v0|2)\b"}[arch]
for name in ("take_closed", "take_open", "give_closed", "give_open"):
    wanted = integer.get(name)
    assert bool(re.search(wanted or register, bodies[name])) == bool(wanted), (name, bodies[name])

dump = shutil.which("llvm-dwarfdump")
if dump:
    obj = work / "forms.o"
    subprocess.check_call([cc, "-O2", "-g", "-c", "-target", TARGET, source, "-o", obj])
    subprocess.check_call([dump, "--verify", obj], stdout=subprocess.DEVNULL)
    info = subprocess.check_output([dump, "--debug-info", obj], text=True)
    record = re.search(r'DW_TAG_structure_type\n\s+DW_AT_name\s+\("open"\).*?NULL', info, re.S)[0]
    assert re.search(r'DW_AT_byte_size\s+\((8|0x08)\)', record), record
    assert re.search(r'\("rest"\)\n\s+DW_AT_type\s+\(0x\w+ "f64\[\]"\)\n\s+DW_AT_data_member_location\s+\((8|0x08)\)',
                     record), record
