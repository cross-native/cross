# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check both the packed path and its independent optimization control."""
import os
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
flags = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"],
    "aarch64": ["-target", "aarch64-linux-gnu", "-mabi=aapcs64"],
    "mips": ["-mprofile=vr4300-o32"],
    "powerpc": ["-mprofile=gamecube"],
}


def compile_with(*extra):
    return subprocess.check_output(
        [cc, *flags[arch], "-O2", "-fcheck-machine-writes", "-ffp-contract=off",
         *extra, "-S", source, "-o", "-"], env=dict(os.environ, CROSS_VERIFY_MIR="1"), text=True)


def body(asm, name):
    return re.split(r"^\w+:", asm.split("\n" + name + ":")[1], maxsplit=1, flags=re.M)[0]


on = compile_with()
off = compile_with("-fno-tree-slp-vectorize")
if arch in ("x86_64", "aarch64"):
    loops = compile_with("-fno-unroll-loops")
    product = "mulps" if arch == "x86_64" else "fmul v"
    assert product in body(loops, "project")
    assert product not in body(loops, "separated")
if arch == "x86_64":
    # Stack arguments provide two complete rows without scalar captures.
    for fun, count in [("square_rows", 2), ("shared_rows", 4)]:
        packed = body(on, fun)
        assert packed.count("mulps") == count and "mulps" not in body(off, fun)
        assert not re.search(r"\b(movd|unpcklps)\b", packed)
    # Never read the intervening tag as part of a four-lane load.
    assert not re.search(r"\bmov(?:dqu|ups|dqa|aps)\s+[^,\n]*\(", body(on, "square_split"))
    rows = body(on, "matrix_rows")
    assert rows.count("mulps") == 16 and "mulss" in rows
    assert body(on, "double_rows").count("mulpd") == 32
    assert body(on, "double_vector").count("mulpd") == 8
    assert body(on, "matrix_vector").count("mulps") == 4
    assert body(on, "affine_rows").count("mulps") == 9
    assert "mulps" in body(on, "product") and "mulps" not in body(off, "product")
    assert "mulps" in body(compile_with("-fno-tree-loop-vectorize"), "product")
    assert re.search(r"cmp\w*ps", body(on, "split_rows"))
    assert body(on, "converted_columns").count("cvtdq2ps") == 1
    assert "cvtdq2ps" not in body(on, "mixed_columns")
    assert "unpck" in body(on, "columns") and "unpck" not in body(off, "columns")
    assert "addps" not in body(on, "ordered")
    row = body(on, "row_by_value")
    assert row.count("mulps") == 2 and "shuf" not in row and "unpck" not in row, row
    assert "mulps" in body(on, "dot_by_value")
    assert "subps" in body(on, "pair_by_value")
    assert "mulps" not in body(off, "row_by_value")
    assert "movaps" not in row
    assert "pshufd" in body(on, "backwards")
    assert "mulps" in body(on, "turn_pair")
    for abi in ("x", "sysv_abi"):
        three = body(compile_with("-mabi=" + abi), "scale_three")
        assert "movq" not in three and "movd" not in three, three
    avx = compile_with("-march=x86-64-v3")
    assert body(avx, "double_rows").count("vmulpd") == 16
    assert body(avx, "double_vector").count("vmulpd") == 4
    assert "vpmulld" in body(avx, "word_rows")
    assert "vaddsubps" in body(avx, "turn_pair")
    assert body(avx, "gather_four").count("vinsertps") == 3
    assert "vunpcklps" in body(avx, "every_other")
    assert "vperm2f128" in body(avx, "flip_rows")
    assert "vpermd" in body(avx, "shuffle_rows")
    local = body(avx, "wide_rows")
    assert "%ymm" in local and re.search(r"andq\s+\$-32,", local), local
    wide = body(avx, "scale_rows")
    assert wide.count("vmulps") == 1 and "%ymm" in wide, wide
elif arch == "aarch64":
    square = body(on, "square_rows")
    assert square.count("fmul v") == 2 and "[sp" not in square, square
    assert square.count("ldp q") * 2 + square.count("ldr q") == 2, square
    assert square.count("stp q") * 2 + square.count("str q") == 2, square
    assert re.search(r"fmul\s+v\d+\.4s", body(on, "product"))
    assert re.search(r"fcm\w+\s+v\d+\.4s", body(on, "split_rows"))
    assert re.search(r"scvtf\s+v", body(on, "converted_columns"))
    assert not re.search(r"scvtf\s+v", body(on, "mixed_columns"))
    assert re.search(r"(zip|trn)[12]", body(on, "columns"))
    assert "rev64" in body(on, "transpose_pair")
    matrix = body(on, "row_times_matrix")
    assert re.search(r"fmul\s+v\d+\.4s, v\d+\.4s, v\d+\.s\[3\]", matrix), matrix
    assert re.search(r"fmul\s+s", matrix), matrix
    # Four input rows and four invariant coefficient rows. All four
    # products reuse those coefficients, with a scalar loop on overlap.
    rows = body(compile_with("-O3"), "matrix_rows")
    assert rows.count("fmul v") == 16 and rows.count("fmul s") == 1, rows
    assert rows.count("ldp q") * 2 + rows.count("ldr q") == 8, rows
    assert rows.count("stp q") * 2 + rows.count("str q") == 4, rows
elif arch == "powerpc":
    assert "ps_mul" in body(on, "product")
else:
    assert on == off
