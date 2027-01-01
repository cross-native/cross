# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run a function whose branches must cross more than the reach of JAL."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, assembler, ld, bits, _ = sys.argv[1:]
start = Path(__file__).resolve().parents[2] / "backend/native/linux_start.x"
qemu = shutil.which("qemu-riscv" + bits) or shutil.which("qemu-riscv" + bits + "-static")
if not qemu:
    print(f"missing qemu-riscv{bits}")
    sys.exit(77)
target = ["-target", f"riscv{bits}-unknown-linux-gnu", f"-march=rv{bits}i", "-mabi=" + ("ilp32" if bits == "32" else "lp64")]


def run(*cmd):
    subprocess.run(cmd, check=True, timeout=60)


# Without M each product is a loop of nine instructions.
count = 2900
value = "x * y"
for constant in range(1, 10):
    value = f"({value} + {constant}) * y"
line = f"            x = {value};\n"
Path("far.x").write_text(f"""static volatile u32 cell = 5;
[[noinline]] static u32 walk(u32 n, u32 y) {{
    u32 x = 1;
    for (u32 i = 0; i < n; i++) {{
        if (i & 1) {{
{line * count}            if (x == cell) return 77;
        }} else {{
            x += 3;
            continue;
        }}
        x ^= i;
    }}
    return x;
}}
global i32 test_entry() {{ return (i32)(walk(5, cell) & 255); }}
""")
x = 1
for i in range(5):
    if i & 1:
        for _ in range(count):
            x = x * 5
            for constant in range(1, 10):
                x = (x + constant) * 5
            x &= 0xffffffff
        x ^= i
    else:
        x = x + 3 & 0xffffffff
run(cc, *target, "-O2", "-DTEST_MAIN=test_entry", "-c", start, "-o", "start.o")
run(cc, *target, "-O1", "-fcheck-machine-writes", "-c", "far.x", "-o", "far.o")
for mode in ("--relax", "--no-relax"):
    run(ld, mode, "-e", "_start", "start.o", "far.o", "-o", "far")
    assert Path("far").stat().st_size > 1 << 20
    status = subprocess.run([qemu, "./far"], timeout=60).returncode
    assert status == x & 255, (mode, status, x & 255)
