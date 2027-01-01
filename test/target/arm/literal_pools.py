# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Literal pools stand behind blocks that do not go on, so no jump leads round them."""

from pathlib import Path
import random
import re
import shutil
import subprocess
import sys

cc, assembler, ld, directory = sys.argv[1:]
startup = Path(__file__).resolve().parents[2] / "backend/native/linux_start.x"
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
qemu = shutil.which("qemu-arm") or shutil.which("qemu-arm-static")
if not qemu:
    sys.exit(77)

SMALL = """
[[noinline]] global u32 pick(u32 k) {
    if (k == 0) return seed ^ 0x9e3779b9u32;
    if (k == 1) return seed * 0x85ebca6bu32;
    sum += 0xc2b2ae35u32;
    return weights[k & 7u32] + 0x27d4eb2fu32;
}
"""
ARMS = 120


def steps(floating):
    """Arms that each load constants of their own and return, and the result of every one."""
    rng = random.Random(27)
    kind, unit = ("f32", "f32") if floating else ("u32", "u32")
    text = [f"[[noinline]] global {kind} steps(u32 k) {{"]
    results = []
    for arm in range(ARMS):
        if floating:
            a, b, c = (rng.randrange(1025, 4096) / 1024 for _ in range(3))
            results.append((5 * a + b) * 4 + c)
        else:
            a, b, c = (rng.getrandbits(32) | 0x10010001 for _ in range(3))
            results.append(((5 * a ^ b) * 4 + c) % (1 << 32))
        first = f"last * {a}{unit} + {b}{unit}" if floating else f"last * {a}{unit} ^ {b}{unit}"
        text.append(f"    if (k == {arm}) {{\n        last = {first};\n        last = last * 4{'.0' if floating else ''}{unit};\n"
                    f"        return last + {c}{unit};\n    }}")
    text.append(f"    return last;\n}}")
    calls = "".join(f"    last = 5{'.0' if floating else ''}{unit};\n    if (steps({k}) != {r}{unit}) return {k + 10};\n"
                    for k, r in enumerate(results))
    return f"global volatile {kind} last;\n" + "\n".join(text), calls


def pools(text):
    """How many pools a listing holds and how many of them code jumps over."""
    lines = [line.strip() for line in text.splitlines()]
    lines = [line for line in lines if line and not re.match(r"@|\.(p2align|size|type|globl)\b", line)]
    count = jumps = at = 0
    while at < len(lines):
        if not lines[at].startswith(".long"):
            at += 1
            continue
        before = at - 1
        while lines[before].endswith(":"):
            before -= 1
        while at < len(lines) and (lines[at].startswith(".long") or lines[at].endswith(":")):
            at += 1
        count += 1
        jump = re.match(r"b(?:\.[nw])?\s+(\S+)$", lines[before])
        jumps += bool(jump and jump[1] + ":" == lines[at - 1])
    return count, jumps


for arch, cpu, options, floating in (
        ("armv5te", "arm926", (), False), ("armv4t", "arm926", ("-mthumb",), False),
        ("armv7", "cortex-a9", ("-mthumb", "-mabi=aapcs_vfp", "-ffp-contract=off"), True)):
    target = ("-target", arch + "-none-eabi", "-fno-jump-tables")
    subprocess.run([cc, *target[:2], "-O2", "-c", startup, "-o", work / "start.o"], check=True)
    body, calls = steps(floating)
    source = work / f"{arch}.x"
    source.write_text("global volatile u32 seed = 5, sum;\nglobal u32 weights[8] = {1, 2, 3, 5, 7, 11, 13, 17};\n" + SMALL + body +
                      "\nglobal i32 test_main() {\n"
                      f"    if (pick(0) != {5 ^ 0x9e3779b9}u32) return 1;\n"
                      f"    if (pick(1) != {5 * 0x85ebca6b % (1 << 32)}u32) return 2;\n"
                      f"    if (pick(6) != {13 + 0x27d4eb2f}u32 || sum != {0xc2b2ae35}u32) return 3;\n{calls}    return 0;\n}}\n")
    for level in ("-O2", "-Os"):
        obj = work / "test.o"
        subprocess.run([cc, *target, *options, level, "-fcheck-machine-writes", "-save-temps", "-c", source, "-o", obj], check=True)
        text = obj.with_suffix(".s").read_text()
        functions = {name: text.split(f"\n{name}:\n")[1].split(".size")[0] for name in ("pick", "steps")}
        assert pools(functions["pick"])[1] == 0, (arch, level)
        count, jumps = pools(functions["steps"])
        assert count > 1 and jumps == 0, (arch, level, count, jumps)
        subprocess.run([ld, work / "start.o", obj, "-o", work / "app"], check=True)
        subprocess.run([qemu, "-cpu", cpu, work / "app"], check=True, timeout=60)

# A pool that falls due at a jump table follows the table.
for count in range(240, 265, 5):
    rng = random.Random(count)
    keys = [rng.getrandbits(32) | 0x10010001 for _ in range(count)]
    result = 7
    for key in keys:
        result = ((result ^ key) + 3) % (1 << 32)
    source = work / "table.x"
    source.write_text("global volatile u32 last = 3;\n[[noinline]] global u32 choose(u32 k) {\n    u32 x = k;\n" +
                      "".join(f"    x = (x ^ {key}u32) + last;\n" for key in keys) + "    switch (k) {\n" +
                      "".join(f"    case {k}: return x * {2 * k + 3}u32;\n" for k in range(40)) +
                      "    default: return x;\n    }\n}\n"
                      f"global i32 test_main() {{ return choose(7) != {result * 17 % (1 << 32)}u32; }}\n")
    target = ("-target", "armv5te-none-eabi")
    subprocess.run([cc, *target, "-O2", "-c", startup, "-o", work / "start.o"], check=True)
    subprocess.run([cc, *target, "-O2", "-fcheck-machine-writes", "-c", source, "-o", work / "table.o"], check=True)
    subprocess.run([ld, work / "start.o", work / "table.o", "-o", work / "app"], check=True)
    subprocess.run([qemu, "-cpu", "arm926", work / "app"], check=True, timeout=60)
