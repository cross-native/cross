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
    compiled = subprocess.run(
        [args.cc, "-target", "x86_64-unknown-linux-gnu", f"-mabi={args.abi}",
         "-O2", "-g", "-funwind-tables", "-mred-zone", "--print-machine-after=final",
         "-c", source / "frame_program.x", "-o", obj],
        capture_output=True,
        text=True,
    )
    if compiled.returncode:
        raise RuntimeError(compiled.stderr)
    machine = compiled.stderr
    for function in machine.split("# Machine IR after final\n")[1:]:
        if "frame-program" not in function or "frame-addresses local" not in function:
            raise RuntimeError(f"missing final frame plan for {function.splitlines()[0]}")
    for required in ("x86.frame.jump", "x86.frame.push", "unwind(cfa"):
        if required not in machine:
            raise RuntimeError(f"expected selected frame operation {required}")
    if any(op in machine for op in ("x86.stack.allocate", "x86.stack.restore", "x86.call.finish")):
        raise RuntimeError("unexpanded stack operation in final Machine IR")
    subprocess.run(
        [args.cxx, "-std=c++20", "-O2", "-rdynamic",
         f"-DTEST_MS_ABI={int(args.abi == 'ms_abi')}",
         source / "frame_program.cpp", obj, "-o", exe, "-ldl"],
        check=True,
    )
    subprocess.run([exe], check=True)


if __name__ == "__main__":
    main()
