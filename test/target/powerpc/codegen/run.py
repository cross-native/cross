#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile, link and run the PowerPC programs for one ABI."""

import re
import shutil
import subprocess
import sys
from pathlib import Path

cc, assembler, ld, abi = sys.argv[1:5]
work = Path(sys.argv[5])
work.mkdir(parents=True, exist_ok=True)
root = Path(__file__).parent
target = ["-target", "powerpc-unknown-linux-gnu"]
qemu = shutil.which("qemu-ppc") or shutil.which("qemu-ppc-static")


def run(*args):
    subprocess.run(args, check=True, timeout=60)


run(assembler, *target, root / "start.s", "-o", work / "start.o")
for cpu, tune in (("espresso", "750"), ("broadway", "espresso")):
    for level in ("O0", "O2"):
        text = subprocess.check_output([cc, *target, f"-mabi={abi}", f"-march={cpu}", f"-mtune={tune}",
                                        f"-{level}", "-fcheck-machine-writes", "-S", root / "atomics.x",
                                        "-o", "-"], text=True)
        words = [line.strip() for line in text.splitlines()]
        stores = [n for n, word in enumerate(words) if word.startswith("stwcx.")]
        assert stores and text.count("dcbst ") == (len(stores) if cpu == "espresso" else 0)
        if cpu == "espresso":
            for n in stores:
                assert words[n - 1] == "dcbst " + words[n].split(",", 1)[1], words[n - 1:n + 1]

text = subprocess.check_output([cc, *target, f"-mabi={abi}", "-O2", "-S", root / "memory.x", "-o", "-"], text=True)
bodies = {name: body for name, body in re.findall(r"^(\w+):\n(.*?)^\.size \1\b", text, re.M | re.S)}
for name, used in {"load_word": "lwbrx", "half_at": "lhbrx", "store_at": "stwbrx", "store_half": "sthbrx",
                   "length_of": "lwbrx", "set_length": "stwbrx", "store_real": "stwbrx", "ports": "lwbrx",
                   "sum_halves": "lhau", "clamp": "lwzu", "pairs": "lwzu"}.items():
    assert re.search(rf"\t{used} ", bodies[name]), (name, used, bodies[name])
# The bytes of a value with two readers are exchanged in registers.
assert "brx" not in bodies["both"] and "cmplw" not in bodies["clamp"], (bodies["both"], bodies["clamp"])

if abi == "x":
    tests = root.parents[2]
    start = (root / "start.s").read_text()
    for name, entry, expected in (("int128_shifts", "int128_shifts_entry", 1),
                                  ("conversion/int128_float", "int128_float_entry", 180)):
        (work / "wide.s").write_text(start.replace("bl test", f"bl {entry}"))
        run(assembler, *target, work / "wide.s", "-o", work / "wide-start.o")
        for level in ("O0", "O2", "Os"):
            run(cc, *target, "-mabi=x", f"-{level}", "-fcheck-machine-writes", "-c",
                tests / "backend/native" / f"{name}.x", "-o", work / "wide.o")
            run(ld, work / "wide-start.o", work / "wide.o", "-o", work / "wide")
            if qemu:
                status = subprocess.run([qemu, "-cpu", "750", work / "wide"], timeout=15).returncode
                assert status == expected, (entry, level, status)

    # Check the four result words independently of the compiler's caller.
    source = tests / "target/mips/int128_codegen.x"
    (work / "wide.s").write_text(start.replace("bl test", """bl words
        xori 3,3,1
        xori 4,4,2
        xori 5,5,3
        xori 6,6,4
        or 3,3,4
        or 3,3,5
        or 3,3,6"""))
    run(assembler, *target, work / "wide.s", "-o", work / "wide-start.o")
    run(cc, *target, "-O2", "-c", source, "-o", work / "wide.o")
    run(ld, work / "wide-start.o", work / "wide.o", "-o", work / "wide")
    if qemu:
        run(qemu, "-cpu", "750", work / "wide")
    for convention in ("sysv_ppc", "eabi_ppc"):
        result = subprocess.run([cc, *target, f"-mabi={convention}", "-S", source, "-o", "-"],
                                capture_output=True, text=True, timeout=60)
        assert result.returncode == 1 and "passes by reference" in result.stderr, result.stderr

for source in sorted(root.glob("*.x")):
    if source.name == "frames.x":
        # One instruction per call, more than a conditional branch can span.
        text = source.read_text().replace("$::_nop();", "$::_nop();\n" * 8200)
        source = work / source.name
        source.write_text(text)
    for level in ("O0", "Og", "O1", "O2", "O3", "Os", "Oz"):
        program = work / f"{source.stem}-{level}"
        unit = program.with_suffix(".o")
        run(cc, *target, f"-mabi={abi}", f"-{level}", "-fcheck-machine-writes", "-g", "-c", source, "-o", unit)
        run(ld, work / "start.o", unit, "-o", program)
        if qemu:
            status = subprocess.run([qemu, "-cpu", "750", program], timeout=15).returncode
            if status:
                sys.exit(f"{abi} {source.name} -{level}: status {status}")

# An ABI that passes floating values in word registers, doubles in two.
(work / "words.xm").write_text("""abi "words" {
    inherits = "sysv_ppc";
    rule "floating" { match = ["floating"]; action = "direct"; bank = "integer"; min_bits = 32; max_bits = 32; }
    rule "floating-soft" { match = ["floating"]; action = "direct"; bank = "integer"; min_bits = 32; max_bits = 32; }
    rule "floating-soft-wide-argument" {
        match = ["floating"]; action = "split"; bank = "integer"; min_bits = 33; max_bits = 64; unit_bits = 32;
        cursor_alignment = 2; stack_alignment = 8; register_failure = "exhaust"; applies_to = ["arguments"];
    }
    rule "floating-soft-wide-result" {
        match = ["floating"]; action = "split"; bank = "integer"; min_bits = 33; max_bits = 64; unit_bits = 32;
        applies_to = ["results"];
    }
}
""")
(work / "words.x").write_text("""
[[abi("words"), noinline]] global f64 mix(f64 a, i32 b, f32 c, f64 d) { return a * (f64)b + (f64)c - d; }
global i32 test() { return mix(1.5, 4, 2.5f32, 0.25) != 8.25; }
""")
for level in ("O0", "O2"):
    run(cc, *target, f"--model={work / 'words.xm'}", f"-mabi={abi}", f"-{level}", "-c", work / "words.x", "-o", work / "words.o")
    run(ld, work / "start.o", work / "words.o", "-o", work / "words")
    if qemu:
        run(qemu, "-cpu", "750", work / "words")
if not qemu:
    print("skipping: qemu-ppc is not installed")
