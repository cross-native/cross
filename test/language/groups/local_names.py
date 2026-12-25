# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""local_names.py CC AS LD ARCH WORK: a mangling that names local definitions by their source names keeps the copies of
a file in several groups apart, also from the global of a later group and from references to other groups, which keep
their names. Aliases follow their own group's copy, and a private function that one exposes keeps its registered
interface."""
import platform
import struct
import subprocess
import sys
from pathlib import Path

cc, assembler, linker, arch = sys.argv[1:5]
work = Path(sys.argv[5])
work.mkdir(parents=True, exist_ok=True)
SOURCES = {
    "shared": """static u32 count = 5;
static u32 step(u32 x) {
    count += x;
    return count;
}
u32 twice(u32 x) { return step(step(x)); }
""",
    "a": """u32 twice(u32 x);
global u32 run_a(u32 x) { return twice(x); }
global u32 total = 40;
""",
    "b": """u32 twice(u32 x);
global u32 run_b(u32 x) { return twice(x) * 2; }
[[alias("step")]] global u32 step_b(u32 x);
[[alias("count")]] global u32 count_b;
global u32 read_b() { return count_b; }
// Every call that this group sees passes the same constant.
static u32 choose(u32 x, u32 negative) { return negative ? 0 - x : x; }
global u32 keep_b(u32 x) { return choose(x, 0) + choose(x + 1, 0); }
[[alias("choose")]] global u32 choose_b(u32 x, u32 negative);
""",
    # Names that the next file refers to in group a.
    "own": """static u32 run_a(u32 x) { return x + total; }
[[used]] static u32 total = 2;
global u32 own(u32 x) { return run_a(x); }
""",
    # Each group counts by itself: 5, 6, 12.
    "c": """global u32 step(u32 x) { return x + 1000; }
u32 run_a(u32 x);
u32 run_b(u32 x);
u32 total;
u32 own(u32 x);
global u32 step_b(u32 x);
global u32 read_b();
global u32 keep_b(u32 x);
global u32 choose_b(u32 x, u32 negative);
[[export]] global i32 test_main() {
    if (run_a(1) != 12 || run_b(1) != 24 || step(1) != 1001) return 1;
    if (step_b(3) != 15 || read_b() != 15) return 2;
    if (keep_b(5) != 11 || choose_b(7, 0) != 7 || choose_b(7, 1) != 0 - 7u32) return 3;
    if (total != 40 || own(5) != 7) return 4;
    return run_a(0) == 24 ? 0 : 5;
}
""",
}
for name, text in SOURCES.items():
    (work / f"{name}.x").write_text(text)
TARGETS = {"x86_64": [["-target", "x86_64-unknown-linux-gnu"]], "aarch64": [["-target", "aarch64-none-elf"]],
           "mips": [["-mprofile=vr4300-o32"], ["-target", "mips64el-unknown-elf"]]}
LOCAL = {"count", "count.1", "step.1", "step.2", "twice", "twice.1", "choose", "run_a.1", "total.1"}
GLOBAL = {"run_a", "run_b", "step", "step_b", "count_b", "read_b", "keep_b", "choose_b", "total", "own", "test_main"}


def symbols(path):
    """Name to (binding, section, value) of the symbols of an ELF object, all of them defined."""
    data = path.read_bytes()
    wide, order = data[4] == 2, "<" if data[5] == 1 else ">"
    table, = struct.unpack_from(order + ("Q" if wide else "I"), data, 40 if wide else 32)
    size, count = struct.unpack_from(order + "HH", data, 58 if wide else 46)
    headers = [struct.unpack_from(order + ("IIQQQQIIQQ" if wide else "10I"), data, table + size * i) for i in range(count)]
    result = {}
    for header in headers:
        if header[1] != 2:
            continue
        strings = headers[header[6]][4]
        for at in range(header[4], header[4] + header[5], 24 if wide else 16):
            if wide:
                name, info, _, section, value = struct.unpack_from(order + "IBBHQ", data, at)
            else:
                name, value, _, info, _, section = struct.unpack_from(order + "IIIBBH", data, at)
            text = data[strings + name:].split(b"\0", 1)[0].decode()
            if info & 15 in (0, 1, 2) and text and not text.startswith(("$", ".")):
                assert section, f"undefined reference to {text}"
                assert text not in result, f"two definitions of {text}"
                result[text] = ("local" if info >> 4 == 0 else "global", section, value)
    return result


inputs = [f"{group}={name}.x" for group, name in (("a", "a"), ("a", "shared"), ("b", "b"), ("b", "shared"), ("c", "own"), ("c", "c"))]
for index, target in enumerate(TARGETS[arch]):
    for flags in (["-O0"], ["-O2", "-g", "-fno-inline"], ["-Os", "-fwhole-program", "-fno-inline"]):
        unit = work / f"{index}{flags[0]}.o"
        subprocess.run([cc, *target, "-mmangling=plain", *flags, "-c", *inputs, "-o", unit], cwd=work, check=True)
        found = symbols(unit)
        bound = {kind: {name for name, (binding, *_) in found.items() if binding == kind} for kind in ("local", "global")}
        if "-fwhole-program" not in flags:
            assert bound == {"local": LOCAL, "global": GLOBAL}, bound
        assert found["step_b"][1:] == found["step.2"][1:] and found["count_b"][1:] == found["count.1"][1:], found
        if arch != "x86_64" or platform.system() != "Linux" or platform.machine() not in ("x86_64", "amd64"):
            continue
        script = work / "start.s"
        script.write_text("\t.globl _start\n_start:\n\tcall test_main\n\tmovl %eax, %edi\n\tmovl $60, %eax\n\tsyscall\n")
        entry = work / "start.o"
        subprocess.run([assembler, *target, script, "-o", entry], check=True)
        program = work / f"{index}{flags[0]}"
        subprocess.run([linker, entry, unit, "-o", program], check=True)
        status = subprocess.run([program], timeout=20).returncode
        assert status == 0, (flags, status)
print("local names stay apart")
