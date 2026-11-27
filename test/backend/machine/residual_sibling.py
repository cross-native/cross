#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import argparse
from pathlib import Path
import re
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
    for enabled in (True, False):
        name = "sibling" if enabled else "ordinary"
        obj = args.output / (name + ".o")
        result = subprocess.run(
            [args.cc, "-target", "x86_64-unknown-linux-gnu", f"-mabi={args.abi}",
             "-O2", "-fno-eval-calls",
             "-foptimize-sibling-calls" if enabled else "-fno-optimize-sibling-calls",
             "--print-machine-after=final", "-c", source / "residual_sibling.x", "-o", obj],
            capture_output=True, text=True,
        )
        (args.output / (name + ".machine")).write_text(result.stderr)
        if result.returncode:
            raise RuntimeError(f"compilation failed for {name} call")
        call = re.search(r"^.*\bcall @residual_sibling_target\b.*$", result.stderr, re.MULTILINE)
        if not call or ("tail-transfer" in call.group()) != enabled:
            raise RuntimeError(f"unexpected call selection for {name} call")
        if enabled and ("incoming" not in call.group() or "outgoing" in call.group()):
            raise RuntimeError("sibling call must name its reused incoming stack area")

        executable = args.output / name
        subprocess.run(
            [args.cxx, "-std=c++20", f"-DTEST_MS_ABI={int(args.abi == 'ms_abi')}",
             source / "residual_sibling.cpp", obj, "-o", executable], check=True,
        )
        subprocess.run([executable], check=True)


if __name__ == "__main__":
    main()
