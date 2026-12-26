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
    for use_plt in (True, False):
        plt_flag = "-fplt" if use_plt else "-fno-plt"
        if args.model == "large":
            encoding = "x86.call.indirect slot"
        else:
            encoding = ("x86.call.plt" if use_plt else "x86.call.got") + " @external_function"
        objects = []
        for name, forms in (
            ("relocation_models", (encoding, "x86.address.relocmovq @external_data reloc(gotpcrel)")
             if args.model == "small" else (encoding, "x86.address.reloclabel",
                                           "@_GLOBAL_OFFSET_TABLE_ reloc(got-base-delta)")),
            ("tls_models", ("x86.address.segmentmovq", "x86.address.segmentaddq",
                            "x86.simd.movq @external_tls reloc(gottpoff)")),
        ):
            obj = args.output / (name + plt_flag + ".o")
            result = subprocess.run(
                [args.cc, "-target", "x86_64-unknown-linux-gnu", f"-mabi={args.abi}",
                 f"-mcmodel={args.model}", "-fPIC", plt_flag, "-O2", "-fno-optimize-sibling-calls",
                 "--print-machine-after=final", "-c", native / (name + ".x"), "-o", obj],
                capture_output=True, text=True,
            )
            (args.output / (name + plt_flag + ".machine")).write_text(result.stderr)
            if result.returncode:
                raise RuntimeError(f"compilation failed for {name} with {plt_flag}")
            for form in forms:
                if form not in result.stderr:
                    raise RuntimeError(f"missing selected form {form} in {name}")
            objects.append(obj)

        executable = args.output / ("residual-addresses" + plt_flag)
        subprocess.run(
            [args.cxx, "-std=c++20", "-pthread", f"-DTEST_MS_ABI={int(args.abi == 'ms_abi')}",
             source / "residual_addresses.cpp", *objects, "-o", executable], check=True,
        )
        subprocess.run([executable], check=True)


if __name__ == "__main__":
    main()
