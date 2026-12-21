# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare native ELF assembly and stack usage with and without debug info."""
import argparse
import difflib
from pathlib import Path
import re
import subprocess
import tempfile


def code_lines(assembly):
    """Remove DWARF output, retaining code labels, relocations and data."""
    lines = []
    debug = previous = False
    stack = []
    for line in assembly.splitlines(keepends=True):
        token = line.lstrip()
        if token.startswith((b".section ", b".pushsection ")):
            if token.startswith(b".pushsection "):
                stack.append(debug)
            previous, debug = debug, bool(re.match(rb'\.(?:push)?section\s+"?\.debug(?:_|\b)', token))
        elif token.startswith((b".text", b".data", b".bss", b".rodata")):
            previous, debug = debug, False
        elif token.startswith(b".popsection") and stack:
            previous, debug = debug, stack.pop()
            if previous:
                continue
        elif token.startswith(b".previous"):
            previous, debug = debug, previous
            if previous:
                continue
        if debug or token.startswith((b".cfi_", b".loc ", b".file ")):
            continue
        if token.rstrip().endswith(b":") and token.startswith((b".Lcross.debug.", b".Lline_table_start")):
            continue
        lines.append(line)
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cc")
    parser.add_argument("arch", choices=("mips", "aarch64", "x86_64"))
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    flags = {
        "mips": ["-mprofile=vr4300-o32"],
        "aarch64": ["-target", "aarch64-none-elf"],
        "x86_64": ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"],
    }[args.arch]
    tests = Path(__file__).resolve().parents[2]
    cases = ["middle/load_pre.x", "middle/load_pre_edges.x", "middle/load_pre_room.x",
             "middle/span_limit.x", "middle/guarded_read.x", "middle/unroll_pressure.x",
             "backend/native/debug_info_inline_values.x"]
    cases.extend({
        "mips": ["backend/native/shrink_wrap/mips.x"],
        "aarch64": ["target/aarch64/codegen/tail_frames.x",
                    "target/aarch64/codegen/preschedule.x", "middle/call_restores.x"],
        "x86_64": ["middle/wide_division_policy.x", "backend/native/debug_info.x",
                   "backend/native/debug_info_copies.x", "backend/machine/loop_constants.x"],
    }[args.arch])
    variants = [(name, flags) for name in cases]
    if args.arch == "x86_64":
        variants.append(("target/x86_64/indexed_arithmetic.x", [*flags, "-march=x86-64-v3"]))
    args.directory.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=args.directory) as directory:
        for name, target_flags in variants:
            for opt in ("O1", "O2", "O3", "Os"):
                result = []
                for mode in ("plain", "debug"):
                    assembly = Path(directory) / (mode + ".s")
                    stack = assembly.with_suffix(".su")
                    stack.unlink(missing_ok=True)
                    debug_flags = ["-g"] if mode == "debug" else []
                    subprocess.run([args.cc, "-S", *target_flags, "-" + opt, *debug_flags,
                                    "-ffp-contract=off", "-fstack-usage", tests / name,
                                    "-o", assembly], check=True)
                    result.append((code_lines(assembly.read_bytes()), stack.read_bytes().splitlines(True)))
                for index, kind in enumerate(("assembly", "stack usage")):
                    left, right = result[0][index], result[1][index]
                    if left != right:
                        delta = difflib.diff_bytes(difflib.unified_diff, left, right, b"plain", b"debug")
                        raise SystemExit(f"{args.arch} -{opt} {name}: {kind}\n" +
                                         b"".join(delta).decode(errors="replace"))


if __name__ == "__main__":
    main()
