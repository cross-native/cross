# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise both banks, including integer fallback and F without D."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, assembler, ld, bits, _ = sys.argv[1:]
start = Path(__file__).resolve().parents[2] / "backend/native/linux_start.x"
root = Path(__file__).resolve().parent
qemu = shutil.which("qemu-riscv" + bits) or shutil.which("qemu-riscv" + bits + "-static")
target = ["-target", f"riscv{bits}-unknown-linux-gnu"]
abi = "ilp32" if bits == "32" else "lp64"


def run(*args):
    subprocess.run(args, check=True, timeout=90)


for isa, suffix in (("gc", "d"), ("imafc", "f"), ("gc", "f"), ("gc", "")):
    flags = [*target, f"-march=rv{bits}{isa}", "-mabi=" + abi + suffix]
    for source in (root / "floating.x", root / "../../language/semantics/floating_intrinsics.x", root / "soft.x"):
        entry = "test_entry" if source.name == "floating_intrinsics.x" else "test_main"
        run(cc, *flags, "-O2", "-DTEST_MAIN=" + entry, "-c", start, "-o", "start.o")
        for level in ("-O0", "-O2", "-Os"):
            run(cc, *flags, level, "-fcheck-machine-writes", "-c", source, "-o", "test.o")
            run(ld, "-e", "_start", "start.o", "test.o", "-o", "test")
            if qemu:
                run(qemu, "./test")
    run(cc, *flags, "-O2", "-ffp-contract=off", "-S", root / "floating.x", "-o", "test.s")
    text = Path("test.s").read_text()
    assert "fmul.s " in text and "fmadd.s " not in text
    assert ("fcvt.w.d " in text) == (isa == "gc")
    if isa == "gc" and suffix == "d":
        run(cc, *flags[:-1], "-O2", "-ffp-contract=off", "-S", root / "floating.x", "-o", "default.s")
        assert text == Path("default.s").read_text()
        for name, op in (("load_real", "flw"), ("store_real", "fsw")):
            body = text.split("\n" + name + ":")[1].split(".size")[0]
            assert op + " " in body and "fmv." not in body

if bits == "32":
    run(cc, *target, "-march=rv32gc", "-O2", "-S", root / "soft.x", "-o", "soft.s")
    assert "__cross_mul_f128:" in Path("soft.s").read_text()

# A loop-carried swap with no free F register must use a stack slot.
flags = [*target, f"-march=rv{bits}gc"]
run(cc, *flags, "-O2", "-fcheck-machine-writes", *[f"-ffixed-f{i}" for i in range(32) if i not in (10, 11)],
    "-c", root / "exchange.x", "-o", "exchange.o")
run(cc, *flags, "-O2", "-c", start, "-o", "start.o")
run(ld, "-e", "_start", "start.o", "exchange.o", "-o", "exchange")
if qemu:
    run(qemu, "./exchange")

run(cc, *target, f"-march=rv{bits}gc_zfa", "-O2", "-ffp-contract=fast", "-S", root / "floating.x", "-o", "fast.s")
fast = Path("fast.s").read_text()
assert "fmadd.s " in fast and "fli.s " in fast
run(assembler, *target, f"-march=rv{bits}gc_zfa", "fast.s", "-o", "fast.o")
if not qemu:
    sys.exit(77)
