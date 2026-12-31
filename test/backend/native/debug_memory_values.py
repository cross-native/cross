# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stops see variables in memory, on the stack and in shared code as their statements left them."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, arch = sys.argv[1:]
dump = shutil.which("llvm-dwarfdump")
disassemble = shutil.which("llvm-objdump")
if not dump or not disassemble:
    sys.exit(77)
source = Path(__file__).with_suffix(".x")
lines = source.read_text().splitlines()
target, store = {
    "x86_64": (["x86_64-linux-gnu"], r"movw\s+%\w+, 0x\w+\(%rsp\)"),
    "aarch64": (["aarch64-linux-gnu"], r"strh\s+w\d+, \[sp"),
    "arm": (["armv7-linux-gnueabihf"], r"strh\s+r\d+, \[(sp|r\d+)"),
    "mips": (["mips-linux-gnu"], r"sh\s+\$\d+, 0x\w+\(\$sp\)"),
    "powerpc": (["powerpc-linux-gnu"], r"sth\s+\d+, \d+\(1\)"),
}[arch]


def read(tool, *flags):
    return subprocess.check_output([tool, *flags], text=True)


class Object:
    def __init__(self, *options):
        path = Path("memory" + "".join(options) + ".o")
        subprocess.run([cc, "-c", "-g", *options, "-target", *target, source, "-o", path], check=True)
        subprocess.run([dump, "--verify", path], check=True)
        self.info = read(dump, "--debug-info", path)
        self.rows = read(dump, "--debug-line", path)
        self.text = read(disassemble, "-d", "--no-show-raw-insn", path)

    def stops(self, statement):
        number, = [n for n, line in enumerate(lines, 1) if statement in line]
        return [int(pc, 16) for pc in re.findall(rf"(?m)^(0x\w+)\s+{number}\s.*\bis_stmt\b", self.rows)]

    def at(self, name, pc):
        for die in re.split("DW_TAG_(?:variable|formal_parameter)", self.info)[1:]:
            attrs = die.split("\n\n")[0]
            if not re.search(rf'DW_AT_name\s+\("{name}"\)', attrs) or "DW_AT_location" not in attrs:
                continue
            ranges = re.findall(r"\[(0x\w+), (0x\w+)\): (.*)", attrs)
            if not ranges:
                return re.search(r"DW_AT_location\s+\((DW_OP.*)\)", attrs)[1]
            return next((e.rstrip(")") for low, high, e in ranges if int(low, 16) <= pc < int(high, 16)), "")
        return ""

    def passed(self, callee):
        """What each call of a function passes, by the callee's register."""
        return [dict(re.findall(r"DW_AT_location\s+\(DW_OP_reg(\d+).*\)\n\s*DW_AT_call_value\s+\((.*)\)", site))
                for site in re.findall(rf'(?s)DW_AT_call_origin\s+\(0x\w+ "{callee}"\)(.*?)DW_TAG_(?!call_site_parameter)',
                                       self.info)]

    def code(self, function, pattern):
        body = re.search(rf"(?s)<\w*{function}>:\n(.*?)(\n\n|\Z)", self.text)[1]
        return [(int(m[1], 16), m) for m in re.finditer(r"(?m)^\s*([0-9a-f]+):\s+" + pattern, body)]


memory = re.compile(r"DW_OP_(fbreg|breg)")
for level in ("-O1", "-O2", "-Os"):
    o = Object(level)
    # The first assignment is in no store.
    first = o.at("again", min(o.stops("again = x ^ 9")))
    assert "DW_OP_constu 0x0" in first, (level, first)
    assert memory.search(o.at("again", max(o.stops("h += look(&again)")))), level

    # The local is not in memory before its store has run. A stop of the
    # next statement that comes first does not show what the cell held.
    written = min(pc for pc, _ in o.code("waiting", store) if pc >= min(o.stops("u16 origin =")))
    calls = o.stops("return path(tree")
    assert calls, level
    for pc in calls:
        assert pc > written or not memory.search(o.at("origin", pc)), (level, hex(pc), hex(written))

    # What a removed loop assigned is unknown behind it.
    assert "DW_OP_constu 0x0" not in o.at("count", min(o.stops("observed = a;"))), level

    # Where the ends of the arms are shared, neither has a stop.
    assert bool(o.stops("// First end")) == bool(o.stops("// Second end")), level

    # A record argument needs no copy to be seen.
    assert memory.search(o.at("given", min(o.stops("// Inspect given")))), level

    # A shared call tells only what is passed on both paths.
    calls = o.passed("consume")
    constants = sorted(v for call in calls for v in call.values() if "constu" in v)
    if len(calls) == 1:
        assert calls[0] and not constants, (level, calls)
    else:
        assert constants == ["DW_OP_constu 0x3", "DW_OP_constu 0x7"], (level, calls)

    if arch == "mips" and level == "-O1":
        # The step has run in the slot, but its statement begins here.
        stepped = [m[2] for _, m in o.code("merged", r"addiu\s+\$(\d+), \$(?!\2\b|zero)\w+, 0x1\b")]
        begins = o.at("left", min(o.stops("v = x[left++]")))
        assert stepped and begins and not any(begins.startswith(f"DW_OP_reg{reg} ") for reg in stepped), begins

    if level == "-O2":
        kept = o.at("kept", min(o.stops("h ^= kept >> 3")))
        assert not memory.search(kept), kept

    if arch == "mips":
        # A narrow argument is in the low bytes of the word that its caller stored.
        pc, _ = o.code("narrow", r"addiu\s+\$sp, \$sp, -")[0]
        assert int(re.search(r"DW_OP_fbreg \+(\d+)", o.at("last", pc))[1]) % 4 == 2, level

if abi := {"aarch64": "aapcs64", "powerpc": "sysv_ppc"}.get(arch):
    # Nor one that arrives as a pointer.
    o = Object("-O2", "-mabi=" + abi)
    assert o.at("given", min(o.stops("// Inspect given"))).startswith("DW_OP_breg")

if arch == "powerpc":
    # A constant is whole after the second of its instructions.
    o = Object("-O2", "-mno-hard-float")
    (pc, half), = o.code("constant", r"ori (\d+), \2, 49152")
    assert o.at("whole", pc + 4).startswith(f"DW_OP_reg{half[2]} ") and not o.at("whole", pc), o.at("whole", pc)

# The jump out of an arm is not another visit to the test.
o = Object("-O0")
assert max(o.stops("if (h > 40)")) < min(o.stops("h -= table[3]"))

# A row can have every option also where units share its file.
Path("shared.xh").write_text("""static inline u32 folded(const u32* table, u32 n, u32 k) {
    u32 sum = 0;
    for (u32 at = 0; at != n; at++) {
        sum ^= table[(k * k) & 31] + at;
        if (sum & 1) sum += table[(k * k) & 31]; else sum -= k * k;
    }
    return sum;
}
""")
units = []
for name in ("one", "two"):
    units.append(Path(name + ".x"))
    units[-1].write_text(f'#include "shared.xh"\nglobal u32 {name}(const u32* p, u32 n) {{ return folded(p, n, n * 3); }}\n')
subprocess.run([cc, "-c", "-g", "-O2", "-target", *target, *units, "-o", "units.o"], check=True)
rows = read(dump, "--debug-line", "units.o")
row = r"(?m)^0x\w+\s+[3-6]\s+\d+\s+\d+\s+\d+\s+"
assert re.search(row + r"[1-9]\d*\s+0\s*$", rows) and re.search(row + r"\d+\s+0\s+is_stmt$", rows), rows
