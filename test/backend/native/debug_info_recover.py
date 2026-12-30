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

# This externally callable function still has an ABI register for its unread input.
ignored = re.search(r'DW_AT_name\s+\("ignored"\)(.*?)(?=\n0x|\Z)', info, re.S)
assert ignored and f"DW_OP_entry_value(DW_OP_reg{incoming} " in ignored[1], arch

def places(name):
    die = re.search(r'DW_AT_name\s+\("' + name + r'"\)(.*?)(?=\n0x|\Z)', info, re.S)[1]
    return [(int(a, 16), int(b, 16), what) for a, b, what in
            re.findall(r"\[(0x[\da-f]+), (0x[\da-f]+)\): (.*?)\)?$", die, re.M)]


# A call delivers the new value of the parameter and its last read follows
# at once. The incoming value does not come back behind it.
given = places("given")
assert "entry_value" not in given[-1][2] and any("entry_value" in place[2] for place in given), (arch, given)
assert all(a >= y or b <= x or p != q for a, b, p in places("early") for x, y, q in places("later")), arch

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

if arch == "mips":
    # The invariant floating factors in the GPR bank survive the call and
    # its reloads in their save cells. Their products stay in the loop.
    source = Path(__file__).with_name("register_homes.x")
    subprocess.run([cc, "-c", "-O2", "-g", "-fno-eval-calls", "-fno-move-loop-invariants", *flags, source, "-o", obj],
                   check=True)
    info = subprocess.check_output([dump, "--debug-info", obj], text=True)
    lines = subprocess.check_output([dump, "--debug-line", obj], text=True)
    line = next(i for i, s in enumerate(source.read_text().splitlines(), 1) if "total += (a0 * a1" in s)
    pc = int(re.search(r"^(0x[\da-f]+)\s+" + str(line) + r"\s+", lines, re.M)[1], 16)
    body = info.split('("across_calls")', 1)[1].split("DW_TAG_subprogram", 1)[0]
    for factor in range(7, 13):
        die = body.split(f'("a{factor}")', 1)[1].split("\n0x", 1)[0]
        assert any(int(lo, 16) <= pc < int(hi, 16) for lo, hi in
                   re.findall(r"\[(0x[\da-f]+), (0x[\da-f]+)\): DW_OP_\w+", die)), factor

    # A register-sized save word holds a byte in its low bits.
    narrow = work / "narrow.x"
    names = [f"a{i}" for i in range(30)]
    narrow.write_text("global volatile u8 incoming[30];\nglobal volatile u32 seen;\n"
                      "[[noinline, runtime_only]] global u32 probe(in u32 n) { seen = n; return seen; }\n"
                      "global u32 entry(in u32 n) {\n" +
                      "".join(f"    u8 {name} = incoming[{i}];\n" for i, name in enumerate(names)) +
                      "    u32 tick = probe(n);\n    seen = tick;\n    return tick + " +
                      " + ".join("(u32)" + name for name in names) + ";\n}\n")
    for target, low in [(["-mprofile=vr4300-o32"], 3), (["-target", "mipsel-unknown-elf",
                                                         "-mabi=o32", "-march=mips32r2"], 0)]:
        subprocess.run([cc, "-c", "-g", "-O2", "-fno-ipa-ra", "-fno-eval-calls",
                        *target, narrow, "-o", obj], check=True)
        subprocess.run([dump, "--verify", obj], check=True)
        info = subprocess.check_output([dump, "--debug-info", obj], text=True)
        offsets = [int(offset) for die in re.split(r"\n0x[0-9a-f]+:", info)
                   if re.search(r'DW_AT_name\s+\("a\d+"\)', die)
                   for offset in re.findall(r"DW_OP_fbreg (-?\d+)", die)]
        assert offsets and all(offset % 4 == low for offset in offsets), (target, offsets)

# A dead register on a branch, an invariant inline actual, and an unread
# wide parameter reconstructed from its caller's register pieces.
source = Path(__file__).with_name("debug_info_tracking.x")
subprocess.run([cc, "-c", "-g", "-O2", "-fno-eval-calls", "-fno-ipa-ra",
                *flags, source, "-o", obj], check=True)
subprocess.run([dump, "--verify", obj], check=True)
info = subprocess.check_output([dump, "--debug-info", obj], text=True)
lines = subprocess.check_output([dump, "--debug-line", obj], text=True)
# GNU tools start reading a line program in file 1.
names = re.findall(r'file_names\[\s*\d+\]:\s+name: "([^"]*)"', lines)
assert len(names) == 2 and names[0].endswith(names[1]), names
line = next(i for i, text in enumerate(source.read_text().splitlines(), 1) if "trace = 11u32" in text)
pc = int(re.search(r"^(0x[\da-f]+)\s+" + str(line) + r"\s+", lines, re.M)[1], 16)
saved = info.split('("saved")', 1)[1].split("\n0x", 1)[0]
assert any(int(a, 16) <= pc < int(b, 16) for a, b in
           re.findall(r"\[(0x[\da-f]+), (0x[\da-f]+)\): DW_OP_reg", saved)), arch
bias = re.search(r'DW_AT_abstract_origin\s+\(0x\w+ "bias"\)(.*?)(?=\n0x|\Z)', info, re.S)
assert bias and re.search(r'DW_AT_location.*DW_OP_constu 0x11\b', bias[1], re.S), arch
assert re.search(r'DW_AT_call_value\s+\(DW_OP_constu 0x29\)', info), arch
if arch == "mips":
    assert "DW_OP_constu 0x11223344)" in info and "DW_OP_constu 0x55667788)" in info
else:
    assert "DW_OP_constu 0x1122334455667788)" in info

# An argument computed at runtime can be recovered from the caller.
assert re.search(r"DW_AT_call_value\s+\(DW_OP_bregx ", info), arch
