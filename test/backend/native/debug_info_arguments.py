# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""At -O0 every parameter stays in memory for a debugger up to the return.

At -O2 a caller's frame, which a debugger looks up inside the call, does not
name a register that the callee can change, and the value that an argument had
on entry is named only where an address-sized stack can hold it. A parameter
on the stack keeps its place in the caller's area, unless a sibling call fills
that area again."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, output, arch = sys.argv[1:]
dump = shutil.which("llvm-dwarfdump")
if not dump:
    sys.exit(77)
source = Path(__file__).with_suffix(".x")
targets = {
    "x86_64": [("x86_64-unknown-linux-gnu", "sysv_abi")],
    "mips": [("mips-unknown-linux-gnu", "o32")],
    "aarch64": [("aarch64-unknown-linux-gnu", "aapcs64")],
    "arm": [("armv7-unknown-linux-gnueabihf", "aapcs_vfp"), ("thumbv6m-none-eabi", "aapcs")],
    "powerpc": [("powerpc-unknown-linux-gnu", "sysv_ppc")],
}[arch]
stacked = {"x86_64": "hijk", "mips": "cdefghijk", "aarch64": "jk", "arm": "cefghijk", "powerpc": "hijk"}[arch]
line = next(n for n, text in enumerate(source.read_text().splitlines(), 1) if "return total;" in text)
Path(output).mkdir(parents=True, exist_ok=True)


def covered(info, die):
    """Whether the variable has a location at every instruction of the function."""
    if re.search(r"DW_AT_location\t\(DW_OP", die):
        return True
    low, high = (int(re.search(rf"DW_AT_{name}_pc\t\(0x([0-9a-f]+)\)", info)[1], 16) for name in ("low", "high"))
    for first, end in sorted((int(a, 16), int(b, 16)) for a, b in re.findall(r"\[0x([0-9a-f]+), 0x([0-9a-f]+)\): DW", die)):
        if first > low:
            return False
        low = max(low, end)
    return low >= high


for target, abi in targets:
    unit = Path(output) / (target + ".o")
    subprocess.run([cc, "-target", target, "-mabi=" + abi, "-O0", "-g", "-c", source, "-o", unit], check=True, timeout=60)
    rows = subprocess.check_output([dump, "--debug-line", unit], text=True)
    at = int(re.search(rf"^0x([0-9a-f]+) +{line} ", rows, re.M)[1], 16)
    info = subprocess.check_output([dump, "--debug-info", "--name=many", "-c", unit], text=True)
    seen, offsets = {}, {}
    # Two memory places in turn hold the words of a wider parameter.
    memory = r"DW_OP_f?breg[^,)]*(, DW_OP_piece 0x4, DW_OP_f?breg[^,)]*, DW_OP_piece 0x4)?\)?$"
    for die in info.split("DW_TAG_formal_parameter")[1:]:
        die = die.split("DW_TAG_")[0]
        name = re.search(r'DW_AT_name\t\("(\w+)"\)', die)[1]
        whole = re.search(r"DW_AT_location\t\((DW_OP_f?breg[^)]*)\)", die)
        if whole and (at_base := re.search(r"DW_OP_fbreg (-?\d+)", whole[1])):
            offsets[name] = int(at_base[1])
        parts = re.findall(r"\[0x([0-9a-f]+), 0x([0-9a-f]+)\): (.*)", die)
        seen[name] = bool(whole) or any(
            int(first, 16) <= at < int(end, 16) and re.match(memory, place)
            for first, end, place in parts)
    # The words of a u64 argument have no home on MIPS, and software
    # floating point splits an f64 argument before it is bound.
    for name in {"mips-unknown-linux-gnu": "b", "thumbv6m-none-eabi": "d"}.get(target, ""):
        del seen[name]
    assert seen and all(seen.values()), (target, hex(at), seen, info)
    if arch == "mips":
        # A narrow value is at the end of its big-endian word.
        assert offsets["c"] % 4 == 3 and offsets["k"] % 4 == 2, offsets

    subprocess.run([cc, "-target", target, "-mabi=" + abi, "-O2", "-g", "-c", source, "-o", unit], check=True, timeout=60)
    for function in ("many", "relay"):
        info = subprocess.check_output([dump, "--debug-info", "--name=" + function, "-c", unit], text=True)
        for die in info.split("DW_TAG_formal_parameter")[1:]:
            die = die.split("DW_TAG_")[0]
            name = re.search(r'DW_AT_name\t\("(\w+)"\)', die)[1]
            if function == "many":
                assert name not in stacked or covered(info, die), (target, die)
            elif "DW_AT_call_tail_call" in info:
                assert not re.search(r"DW_OP_fbreg [+]?[0-9]", die), (target, die)
    info = subprocess.check_output([dump, "--debug-info", "--name=inside", "-c", unit], text=True)
    after = int(re.search(r"DW_AT_call_return_pc\t\(0x([0-9a-f]+)\)", info)[1], 16)
    wide = not re.match("x86_64|aarch64", target)
    for die in info.split("DW_TAG_formal_parameter")[1:]:
        die = die.split("DW_TAG_")[0]
        for first, end, place in re.findall(r"\[0x([0-9a-f]+), 0x([0-9a-f]+)\): (.*)", die):
            inside = int(first, 16) < after <= int(end, 16)
            assert not (inside and re.match(r"DW_OP_reg", place)), (target, hex(after), die)
            assert not (wide and "f64" in die and "entry_value" in place and "piece" not in place), (target, die)
