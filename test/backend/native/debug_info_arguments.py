# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""At -O0 every parameter stays in memory for a debugger up to the return.

At -O2 a caller's frame, which a debugger looks up inside the call, does not
name a register that the callee can change, and the value that an argument had
on entry is named only where an address-sized stack can hold it. A parameter
on the stack keeps its place in the caller's area, unless a sibling call fills
that area again. A local has a place from its definition to its last use, also
in two registers and in scheduled code, but never one that holds something
else."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, output, arch = sys.argv[1:]
dump, objdump = shutil.which("llvm-dwarfdump"), shutil.which("llvm-objdump")
if not dump or not objdump:
    sys.exit(77)
source = Path(__file__).with_suffix(".x")
targets = {
    "x86_64": [("x86_64-unknown-linux-gnu", "sysv_abi")],
    "mips": [("mips-unknown-linux-gnu", "o32")],
    "aarch64": [("aarch64-unknown-linux-gnu", "aapcs64")],
    "arm": [("armv7-unknown-linux-gnueabihf", "aapcs_vfp"), ("armv5te-unknown-linux-gnueabi", "aapcs"),
            ("thumbv6m-none-eabi", "aapcs")],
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


def check_halves(unit):
    """No word writes either half of a d register inside the range of a variable there."""
    code = subprocess.check_output([objdump, "-d", "--no-show-raw-insn", "--disassemble-symbols=halves", unit], text=True)
    writes = {}
    for at, bank, number in re.findall(r"^ *([0-9a-f]+): +\tv(?!cmp|str|push|stm)\S+\s+([sd])(\d+)", code, re.M):
        writes[int(at, 16)] = {int(number)} if bank == "s" else {2 * int(number), 2 * int(number) + 1}
    info = subprocess.check_output([dump, "--debug-info", "--name=halves", "-c", unit], text=True)
    places = 0
    for die in info.split("DW_TAG_"):
        for first, end, number in re.findall(r"\[0x([0-9a-f]+), 0x([0-9a-f]+)\): DW_OP_regx 0x([45][0-9a-f])\b", die) if '"f64"' in die else ():
            places += 1
            low = int(number, 16) - 64
            for at in range(int(first, 16), int(end, 16) - 4, 4):
                assert not writes.get(at, set()) & {low, low + 1}, (hex(at), code, die)
    assert writes and places, (code, info)


def check_words(unit):
    """A place ends with the word that overwrites it, also before the next instruction's own words."""
    text = subprocess.check_output([objdump, "-d", "--no-show-raw-insn", "--disassemble-symbols=marked", unit], text=True)
    writes = {int(at, 16): int(reg) for at, reg in re.findall(r"^ *([0-9a-f]+): +\t(?!cmp|str|push|bx)\S+\tr(\d+)", text, re.M)}
    info = subprocess.check_output([dump, "--debug-info", "--name=marked", "-c", unit], text=True)
    places = [(int(first, 16), int(end, 16), int(reg)) for first, end, reg in
              re.findall(r"\[0x([0-9a-f]+), 0x([0-9a-f]+)\): DW_OP_reg(\d+) ", info)]
    assert len(places) >= 3 and len(writes) >= 5, (text, info)
    for first, end, reg in places:
        assert not any(writes.get(at) == reg for at in range(first, end - 2, 2)), (hex(first), reg, text, info)


def check_start():
    """A Thumb function symbol is odd. Its code begins at another label."""
    text = subprocess.check_output([cc, "-target", "thumbv6m-none-eabi", "-mabi=aapcs", "-O2", "-g", "-S", source, "-o", "-"],
                                   text=True, timeout=60)
    sections = text[text.index(".section .debug_"):]
    assert not re.search(r"\.(4byte|uleb128)[ \t].*\b(many|relay|steps|halves|marked|inside)\b", sections), sections


def check_long(unit):
    """Where a register is not yet extended, or never holds the upper half, a wider variable has another place or none."""
    code = Path(output) / "long.x"
    code.write_text("""global u32 lowered(in u32 a, in u32 b, in u32 c) {
    u64 pair = ((u64)a << 32) | (u64)(b ^ 0x9e3779b9u32);
    u32 t = ~((u32)((i32)a >> 30) & 31u32);
    u64 u = (u64)((i64)(i16)((u64)(i64)(i32)b ^ pair) >> (((u32)pair - b) & 63u32));
    return t ^ (u32)(u ^ (u >> 32)) ^ c;
}
global u32 scan(in u32 a, in u32 b) {
    u32 sum = b;
    u32 state = a * 2654435761u32 + 150u32;
    u32 steps = 0u32;
    bool more = 1 == 1;
    while (more) {
        state = state * 1664525u32 + 1013904223u32;
        u32 v = (state >> 13u32) & 255u32;
        sum = sum * 3u32 + v;
        steps = steps + 1u32;
        more = v < 102u32;
    }
    return sum ^ steps;
}
""")
    subprocess.run([cc, "-target", "mips64-unknown-linux-gnuabi64", "-O2", "-g", "-c", code, "-o", unit], check=True, timeout=60)
    info = subprocess.check_output([dump, "--debug-info", "--name=pair", unit], text=True)
    assert "DW_AT_location" not in info, info
    info = subprocess.check_output([dump, "--debug-info", "--name=scan", "-c", unit], text=True)
    start = re.search(r"DW_AT_low_pc\t\((0x[0-9a-f]+)\)", info)[1]
    die = next(die for die in info.split("DW_TAG_variable") if '"sum"' in die)
    assert re.search(rf"\[{start}, 0x[0-9a-f]+\): DW_OP_reg5 ", die), die


def check_slot(unit):
    """A word from the loop in the slot of its branch also runs where the loop ends."""
    code = Path(output) / "counted.x"
    code.write_text("""global u32 counted(in u32 a, in u32 n) {
    u32 left = n & 15;
    u32 r = a;
    while (left != 0) {
        r = a * 5 + n;
        left = left - 1;
    }
    u32 low = r % 1000;
    return low ^ a;
}
""")
    subprocess.run([cc, "-target", "mips-unknown-linux-gnu", "-mabi=o32", "-O1", "-g", "-c", code, "-o", unit], check=True, timeout=60)
    text = subprocess.check_output([objdump, "-d", "--no-show-raw-insn", unit], text=True)
    info = subprocess.check_output([dump, "--debug-info", "--name=left", unit], text=True)
    at, reg = re.search(r"^ *([0-9a-f]+): +\tbnez\t\$(\d+),.*\n.*\taddiu\t\$\2, \$\2, -0x1", text, re.M).groups()
    end = int(at, 16) + 8
    places = re.findall(rf"\[0x([0-9a-f]+), 0x([0-9a-f]+)\): DW_OP_reg{reg} ", info)
    assert places and not any(int(first, 16) <= end < int(last, 16) for first, last in places), (hex(end), text, info)


def check_realigned(unit):
    """A spill in a frame that realigns $sp is found from $sp; $fp keeps the incoming frame."""
    code = Path(output) / "realigned.x"
    code.write_text("""[[abi("o32"), noinline]]
global u64 realigned(in u64 a, in u64 b, in u64 c) {
    u64 keep = a ^ c;
    u64 first = a / b;
    u64 second = c / (first | 1);
    return keep + second;
}
""")
    fixed = [f"-ffixed-s{n}" for n in range(8)]
    subprocess.run([cc, "-target", "mips-unknown-linux-gnu", "-O2", "-g", *fixed, "-c", code, "-o", unit], check=True, timeout=60)
    text = subprocess.check_output([objdump, "-d", "--no-show-raw-insn", "--disassemble-symbols=realigned", unit], text=True)
    info = subprocess.check_output([dump, "--debug-info", "--name=keep", unit], text=True)
    assert re.search(r"and\s+\$sp, \$sp", text) and re.search(r"move\s+\$fp, \$sp", text), text
    assert re.search(r"DW_OP_breg29 [^,]*, DW_OP_piece 0x4, DW_OP_breg29 ", info) and "breg30" not in info, (text, info)


def check_single(unit):
    """A floating register holds a single in double format, which an entry value does not convert."""
    code = Path(output) / "unread.x"
    code.write_text("""static i32 unread(f32 value) {
    u32 h = 337269741;
    value = value;
    return (i32)h;
}
global i32 caller(f32 x, i32 n) { return unread(x + (f32)n) + unread((f32)n); }
""")
    subprocess.run([cc, "-target", "powerpc-unknown-linux-gnu", "-Og", "-g", "-c", code, "-o", unit], check=True, timeout=60)
    info = subprocess.check_output([dump, "--debug-info", "--name=unread", "-c", unit], text=True)
    die = info.split("DW_TAG_formal_parameter")[1].split("DW_TAG_")[0]
    assert "DW_OP_regval_type F1" in die and "entry_value" not in die, info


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
    # The words of a u64 argument have no home on MIPS.
    if arch == "mips":
        del seen["b"]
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
    if abi == "aapcs_vfp":
        check_halves(unit)
    if "thumbv6m" in target:
        check_start()
        check_words(unit)
    if arch == "mips":
        check_realigned(Path(output) / "realigned.o")
        check_slot(Path(output) / "counted.o")
        check_long(Path(output) / "long.o")
    if arch == "powerpc":
        check_single(Path(output) / "unread.o")
    info = subprocess.check_output([dump, "--debug-info", "--name=steps", "-c", unit], text=True)
    spans = {}
    for die in info.split("DW_TAG_variable")[1:]:
        parts = re.findall(r"\[0x([0-9a-f]+), 0x([0-9a-f]+)\): DW_OP", die.split("DW_TAG_")[0])
        spans[re.search(r'"(\w+)"', die)[1]] = sum(int(end, 16) - int(first, 16) for first, end in parts)
    # The next operation reads `rest` for the last time, and the last one
    # `twice`, which Thumb-1 keeps in high registers.
    del spans["rest"]
    assert len(spans) == 4 and all(spans.values()) and spans["twice"] >= 16, (target, spans, info)
    info = subprocess.check_output([dump, "--debug-info", "--name=inside", "-c", unit], text=True)
    after = int(re.search(r"DW_AT_call_return_pc\t\(0x([0-9a-f]+)\)", info)[1], 16)
    wide = not re.match("x86_64|aarch64", target)
    for die in info.split("DW_TAG_formal_parameter")[1:]:
        die = die.split("DW_TAG_")[0]
        for first, end, place in re.findall(r"\[0x([0-9a-f]+), 0x([0-9a-f]+)\): (.*)", die):
            inside = int(first, 16) < after <= int(end, 16)
            assert not (inside and re.match(r"DW_OP_reg", place)), (target, hex(after), die)
            assert not (wide and "f64" in die and "entry_value" in place and "piece" not in place), (target, die)
