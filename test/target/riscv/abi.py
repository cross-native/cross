# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check incoming banks and split positions with independent C callees."""

import pathlib
import re
import shutil
import subprocess
import sys

listing, expected, _ = sys.argv[1:]
subprocess.run([listing, "riscv", expected], check=True)
layouts = pathlib.Path(expected).read_text()
checked = 0
for abi in ("ilp32", "ilp32e", "ilp32f", "ilp32d", "lp64", "lp64f", "lp64d"):
    width = 32 if abi.startswith("i") else 64
    count = 6 if abi == "ilp32e" else 8
    hard = abi[-1] in "fd"
    arch = f"rv{width}" + ("emc" if count == 6 else "imafdc")
    longs = ", ".join(f"long a{i}" for i in range(count - 1))
    floats = ", ".join(f"float f{i}" for i in range(8))
    source = f"""
        struct pair {{long lo, hi;}};
        struct mixed {{float f; int i;}};
        long split({longs}, struct pair v) {{return v.hi;}}
        long odd(long first, struct pair v) {{return v.lo;}}
        int mixed(struct mixed v) {{return v.i;}}
        float overflow({floats}, float last) {{return last;}}
    """
    rows = layouts.split(abi + ": (")[1:]
    assert rows and f"{count-1}: x{9+count}[0:{width}] sp+0" in rows[1]
    assert "1: x11[" in rows[0]
    if hard:
        assert "0: f10[0:32] x10[32:64]" in rows[4]
        assert "8: f17" in rows[6]
        assert ("9: x12" if width == 32 else "9: x11") in rows[6]
        assert "8: x10" in rows[11]
    for tool in ("riscv64-linux-gnu-gcc", "clang"):
        if not shutil.which(tool):
            continue
        args = [tool]
        if tool == "clang":
            args += [f"--target=riscv{width}-unknown-elf"]
        args += ["-march=" + arch, "-mabi=" + abi, "-O2", "-S", "-x", "c", "-", "-o", "-"]
        result = subprocess.run(args, input=source, text=True, capture_output=True)
        if result.returncode and (abi == "ilp32e" or "triple" in result.stderr):
            print("unavailable", tool, abi, result.stderr.splitlines()[0])
            continue
        assert not result.returncode, result.stderr
        def body(fn):
            return re.sub(r"\s+", " ", result.stdout.split(fn + ":", 1)[1].split(".size", 1)[0])
        adjust = re.search(r"addi sp,\s*sp,\s*-(\d+)", body("split"))
        offset = int(adjust.group(1)) if adjust else 0
        assert re.search(rf"\b{offset}\(sp\)", body("split")), body("split")
        assert "a1" in body("odd"), body("odd")
        if hard:
            assert not re.search(r"\b(a1|fa0)\b", body("mixed")), body("mixed")
            assert "a0" in body("overflow") and "fa0" in body("overflow"), body("overflow")
        checked += 1
        print(tool, abi)
sys.exit(0 if checked else 77)
