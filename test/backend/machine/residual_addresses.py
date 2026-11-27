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
    parser.add_argument("--model", choices=("small", "large"), required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    source = Path(__file__).parent
    native = source.parent / "native"
    args.output.mkdir(parents=True, exist_ok=True)
    objects = []
    for name, forms in (
        ("relocation_models", ("x86.address.relocmovq",) if args.model == "small"
         else ("x86.address.relocmovabsq", "x86.address.reloclabel")),
        ("tls_models", ("x86.address.segmentmovq", "x86.address.segmentaddq")),
    ):
        obj = args.output / (name + ".o")
        result = subprocess.run(
            [args.cc, "-target", "x86_64-unknown-linux-gnu", f"-mabi={args.abi}",
             f"-mcmodel={args.model}", "-fPIC", "-O2", "--print-machine-after=final",
             "-c", native / (name + ".x"), "-o", obj], capture_output=True, text=True,
        )
        (args.output / (name + ".machine")).write_text(result.stderr)
        if result.returncode:
            raise RuntimeError(f"compilation failed for {name}")
        for form in forms:
            if form not in result.stderr:
                raise RuntimeError(f"missing selected form {form} in {name}")
        objects.append(obj)

    executable = args.output / "residual-addresses"
    subprocess.run(
        [args.cxx, "-std=c++20", "-pthread", f"-DTEST_MS_ABI={int(args.abi == 'ms_abi')}",
         source / "residual_addresses.cpp", *objects, "-o", executable], check=True,
    )
    subprocess.run([executable], check=True)


if __name__ == "__main__":
    main()
