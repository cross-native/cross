#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import argparse
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cc", required=True)
    parser.add_argument("--cxx", required=True)
    parser.add_argument("--abi", choices=("sysv_abi", "ms_abi"), required=True)
    parser.add_argument("--level", choices=("O0", "O2"), required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    source = Path(__file__).parent
    native = source.parent / "native"
    args.output.mkdir(parents=True, exist_ok=True)
    objects = []
    cases = (
        (source / "residual_scalars.x", ("cvtsi2ssq", "cvttsd2siq", "minsd", "maxss")),
        (native / "atomic/runtime.x", ("lock.cmpxchgl", "lock.xaddl", "mfence")),
        (native / "conversion/int128_float.x", ("bsrq", "shrdq", "cvtsi2sdq")),
    )
    for filename, forms in cases:
        obj = args.output / (filename.stem + ".o")
        result = subprocess.run(
            [args.cc, "-target", "x86_64-unknown-linux-gnu", f"-mabi={args.abi}",
             f"-{args.level}", "-fno-eval-calls", "--print-machine-after=final",
             "-c", filename, "-o", obj], capture_output=True, text=True,
        )
        (args.output / (filename.stem + ".machine")).write_text(result.stderr)
        if result.returncode:
            raise RuntimeError(f"compilation failed for {filename.name}")
        for form in (*forms, "x86.split.jump"):
            if not any(token.endswith(form) for token in result.stderr.split()):
                raise RuntimeError(f"missing selected form {form} in {filename.name}")
        objects.append(obj)

    dispatch = args.output / "residual_dispatch.o"
    result = subprocess.run(
        [args.cc, "-target", "x86_64-unknown-linux-gnu", f"-mabi={args.abi}",
         f"-{args.level}", "-fpie", "-fjump-tables", "--print-machine-after=final",
         "-c", source / "residual_dispatch.x", "-o", dispatch],
        capture_output=True, text=True,
    )
    (args.output / "residual_dispatch.machine").write_text(result.stderr)
    if result.returncode:
        raise RuntimeError("dense dispatch failed to compile")
    forms = ("x86.layout.jcc",)
    if args.level == "O2":
        forms += ("x86.layout.table.address", "x86.layout.table.offset",
                  "x86.layout.jmp.indirect")
    for form in forms:
        if form not in result.stderr:
            raise RuntimeError(f"missing selected form {form} in dense dispatch")
    objects.append(dispatch)

    executable = args.output / "residual-scalars"
    subprocess.run(
        [args.cxx, "-no-pie", "-std=c++20", f"-DTEST_MS_ABI={int(args.abi == 'ms_abi')}",
         source / "residual_scalars.cpp", *objects, "-o", executable], check=True,
    )
    subprocess.run([executable], check=True)


if __name__ == "__main__":
    main()
