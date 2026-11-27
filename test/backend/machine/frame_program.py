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
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    source = Path(__file__).parent
    args.output.mkdir(parents=True, exist_ok=True)
    obj = args.output / "frame.o"
    exe = args.output / "frame"
    subprocess.run(
        [args.cc, "-target", "x86_64-unknown-linux-gnu", f"-mabi={args.abi}",
         "-O2", "-g", "-funwind-tables", "-mred-zone", "-c",
         source / "frame_program.x", "-o", obj],
        check=True,
    )
    subprocess.run(
        [args.cxx, "-std=c++20", "-O2", "-rdynamic",
         f"-DTEST_MS_ABI={int(args.abi == 'ms_abi')}",
         source / "frame_program.cpp", obj, "-o", exe, "-ldl"],
        check=True,
    )
    subprocess.run([exe], check=True)


if __name__ == "__main__":
    main()
