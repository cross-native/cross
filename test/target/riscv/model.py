# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import pathlib
import subprocess
import sys

cc = sys.argv[1]


def run(width, arch, *args, ok=True):
    p = subprocess.run([cc, "-target", f"riscv{width}-unknown-elf", "-march=" + arch, *args],
                       capture_output=True, text=True, input="")
    assert (p.returncode == 0) == ok, (arch, p.stderr)
    return p.stdout if ok else p.stderr


pathlib.Path("empty.x").write_text("")
for width in (32, 64):
    text = run(width, f"rv{width}i2p1mac_zba_zbb", "--print-features")
    for ext in ("i", "m", "a", "c", "zba", "zbb", "zca", "zmmul"):
        assert f"::{ext} target extension [enabled]" in text
    assert "code generation for riscv is not implemented" in run(
        width, f"rv{width}i", "-S", "empty.x", ok=False)
    run(width, f"rv{96-width}i", "--print-features", ok=False)
    for bad in ("", "i9p1", "ii", "imm", "iam", "i_", "i_zunknown", "ig"):
        run(width, f"rv{width}{bad}", "--print-features", ok=False)
for cpu in ("sifive-u74", "sifive-p550", "rva20", "rva22", "rva23", "rv64gc_zcb"):
    text = run(64, cpu, "--print-features")
    assert "::f target extension [enabled]" in text
assert "::zca target extension [enabled]" in run(32, "rv32i_zcb", "--print-features")
assert "::e target extension [enabled]" in run(32, "rv32ec", "-mabi=ilp32e", "--print-features")
model = pathlib.Path("compact.xm")
model.write_text('cpu "example" { architecture = "riscv"; features = []; '
                 'feature_spelling = ["!i:3p0", "c", "m", "zba:1p0"]; }\n')
text = run(64, "examplei3p0cm_zba", "--model=" + str(model), "--print-features")
assert "::m target extension [enabled]" in text
